/*
 * volume_fit's least squares (volume_fit.h).
 *
 * Each table is fitted over all the frames together: per frame, its normal equations, a smoothness term between
 * neighbouring entries and a small pull toward 0, and a cost between neighbouring frames, so that among answers that
 * match the pictures about equally well, the solve picks ones close to their neighbours and the look doesn't jump
 * between frames. The unknowns are non-negative.
 *
 * The frames are tied to their neighbours only, so the matrix is block tridiagonal: a chain of blocks. Block principal
 * pivoting (Kim and Park, 2011) solves it, each step one pass along the chain with a dense factorisation per block.
 * When the pivoting cycles, ADMM, which always converges, gives the set of zero entries it starts again from.
 */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "tool_threads.h"
#include "volume_fit.h"

/* ---- Dense matrices ---- */

/* In-place Cholesky factorisation of an m x m matrix (lower). Returns 0 if it isn't positive. */
static int cholesky(double* A, int m) {
	for (int j = 0; j < m; ++j) {
		double sum = A[(size_t)j * m + j];
		for (int k = 0; k < j; ++k)
			sum -= A[(size_t)j * m + k] * A[(size_t)j * m + k];
		if (!(sum > 0))
			return 0;
		const double diagonal = sqrt(sum);
		A[(size_t)j * m + j]  = diagonal;
		for (int i = j + 1; i < m; ++i) {
			double value = A[(size_t)i * m + j];
			for (int k = 0; k < j; ++k)
				value -= A[(size_t)i * m + k] * A[(size_t)j * m + k];
			A[(size_t)i * m + j] = value / diagonal;
		}
	}
	return 1;
}

/* Solves L L^T x = b in place, L from cholesky. */
static void cholesky_solve(const double* L, int m, double* b) {
	for (int i = 0; i < m; ++i) {
		double sum = b[i];
		for (int k = 0; k < i; ++k)
			sum -= L[(size_t)i * m + k] * b[k];
		b[i] = sum / L[(size_t)i * m + i];
	}
	for (int i = m - 1; i >= 0; --i) {
		double sum = b[i];
		for (int k = i + 1; k < m; ++k)
			sum -= L[(size_t)k * m + i] * b[k];
		b[i] = sum / L[(size_t)i * m + i];
	}
}

/* ---- The chain ---- */

/* min 1/2 x^T H x - g^T x, x >= 0, H block tridiagonal: per block i the n x n matrix matrix[i], and between blocks i
 * and i + 1, -coupling[i] times the identity. Scaled so that the diagonal is about 1: x = scale x'. */
typedef struct Chain {
	int      blocks, n;
	double** matrix;   /* per block, n x n, scaled */
	double** target;   /* per block, n, scaled */
	double*  coupling; /* blocks - 1 */
	double** scale;
	/* the pivoting's work */
	uint8_t* free_set;   /* blocks x n: the entries that aren't held at 0 */
	double** factor;     /* per block: the Cholesky factor of the Schur complement on its free entries */
	int**    free_index; /* per block: its free entries */
	int*     free_count;
	int      failed_block; /* the block whose factorisation failed, -1 */
} Chain;

/* The coupling between entry j of block i and of block i + 1, scaled. */
static double coupling_at(const Chain* chain, int i, int j) {
	return chain->coupling[i] * chain->scale[i][j] * chain->scale[i + 1][j];
}

/* Block i's Schur complement on its free entries: its matrix (plus `jitter` on the diagonal when `jittered`), less
 * C^T S_i-1^-1 C, C the coupling to block i - 1 on the entries free in both. `position_before`: each entry's place in
 * block i - 1's free list, -1 if it isn't free there. */
static void schur_complement(const Chain* chain, int i, double* S, int m, const int* position_before, double* column, int jittered,
							 double jitter) {
	const int  n     = chain->n;
	const int* index = chain->free_index[i];
	for (int a = 0; a < m; ++a)
		for (int b = 0; b < m; ++b)
			S[(size_t)a * m + b] = jittered ? chain->matrix[i][(size_t)index[a] * n + index[b]] + (a == b ? jitter : 0.0)
											: chain->matrix[i][(size_t)index[a] * n + index[b]];
	if (i == 0 || chain->free_count[i - 1] == 0)
		return;
	const int before = chain->free_count[i - 1];
	for (int a = 0; a < m; ++a) {
		const int from_a = position_before[index[a]];
		if (from_a < 0)
			continue;
		const double coupling_a = coupling_at(chain, i - 1, index[a]);
		/* column from_a of S_i-1^-1 */
		memset(column, 0, sizeof(double) * before);
		column[from_a] = 1.0;
		cholesky_solve(chain->factor[i - 1], before, column);
		for (int b = 0; b < m; ++b) {
			const int from_b = position_before[index[b]];
			if (from_b < 0)
				continue;
			S[(size_t)b * m + a] -= coupling_at(chain, i - 1, index[b]) * coupling_a * column[from_b];
		}
	}
}

/* Block i's Schur complement factorised; when it's nearly singular on this free set, again with a slightly larger
 * diagonal (the matrix is scaled to a diagonal of about 1). Returns 0 if it can't be. */
static int factor_block(Chain* chain, int i, int m, const int* position_before, double* column) {
	double* S = chain->factor[i];
	schur_complement(chain, i, S, m, position_before, column, 0, 0.0);
	if (m == 0 || cholesky(S, m))
		return 1;
	for (double jitter = 1e-12; jitter <= 1e-6; jitter *= 100) {
		schur_complement(chain, i, S, m, position_before, column, 1, jitter);
		if (cholesky(S, m))
			return 1;
	}
	chain->failed_block = i;
	return 0;
}

/* Solves H_FF x_F = g_F along the chain; x is 0 off the free set. Returns 0 if a factorisation fails. */
static int chain_solve(Chain* chain, double** x) {
	const int blocks = chain->blocks, n = chain->n;
	double*   z               = malloc(sizeof(double) * n);
	double*   before_solution = malloc(sizeof(double) * n);
	double*   column          = malloc(sizeof(double) * n);
	int*      position_before = malloc(sizeof(int) * n);
	int*      position        = malloc(sizeof(int) * n);
	double**  reduced         = calloc((size_t)blocks, sizeof(double*)); /* each block's target, less the coupling's share */
	int       ok              = 1;
	for (int i = 0; i < blocks && ok; ++i) {
		const uint8_t* free_set = chain->free_set + (size_t)i * n;
		int            m        = 0;
		for (int j = 0; j < n; ++j) {
			position[j] = free_set[j] ? m : -1;
			if (free_set[j])
				chain->free_index[i][m++] = j;
		}
		chain->free_count[i] = m;
		reduced[i]           = malloc(sizeof(double) * (m ? m : 1));
		for (int a = 0; a < m; ++a)
			reduced[i][a] = chain->target[i][chain->free_index[i][a]];
		if (i > 0 && m > 0 && chain->free_count[i - 1] > 0) {
			/* z_i -= C^T S_i-1^-1 z_i-1 */
			const int before = chain->free_count[i - 1];
			for (int a = 0; a < before; ++a)
				before_solution[a] = reduced[i - 1][a];
			cholesky_solve(chain->factor[i - 1], before, before_solution);
			for (int a = 0; a < m; ++a) {
				const int from = position_before[chain->free_index[i][a]];
				if (from >= 0)
					reduced[i][a] += coupling_at(chain, i - 1, chain->free_index[i][a]) * before_solution[from];
			}
		}
		ok = factor_block(chain, i, m, position_before, column);
		memcpy(position_before, position, sizeof(int) * n);
	}
	/* back along the chain: x_i = S_i^-1 (z_i - C_i x_i+1) */
	for (int i = blocks - 1; i >= 0 && ok; --i) {
		const int m = chain->free_count[i];
		memset(x[i], 0, sizeof(double) * n);
		if (!m)
			continue;
		for (int a = 0; a < m; ++a) {
			const int j = chain->free_index[i][a];
			z[a]        = reduced[i][a];
			if (i + 1 < blocks && chain->free_set[(size_t)(i + 1) * n + j])
				z[a] += coupling_at(chain, i, j) * x[i + 1][j];
		}
		cholesky_solve(chain->factor[i], m, z);
		for (int a = 0; a < m; ++a)
			x[i][chain->free_index[i][a]] = z[a];
	}
	for (int i = 0; i < blocks; ++i)
		free(reduced[i]);
	free(reduced), free(z), free(before_solution), free(column), free(position_before), free(position);
	return ok;
}

/* Block principal pivoting from the free set in chain->free_set, at most max_steps steps. Returns 1 with the solution
 * in x when no entry is on the wrong side; the steps taken in *steps, and the entries still wrong in *left. */
static int pivot(Chain* chain, double target_largest, double** x, double** gradient, uint8_t* wrong, int max_steps, int* steps, int* left) {
	const int    blocks = chain->blocks, n = chain->n;
	int          fewest = blocks * n + 1, tries_left = 3;
	const double tolerance_gradient = 1e-12 * fmax(target_largest, 1e-300);
	for (*steps = 0; *steps < max_steps; ++*steps) {
		if (!chain_solve(chain, x))
			return 0;
		double largest = 0;
		for (int i = 0; i < blocks; ++i)
			for (int j = 0; j < n; ++j)
				largest = fmax(largest, fabs(x[i][j]));
		const double tolerance_x = 1e-10 * fmax(largest, 1e-300);
		/* the gradient H x - g on the entries held at 0, and which entries are on the wrong side */
		int wrong_count = 0, last_wrong = -1;
		for (int i = 0; i < blocks; ++i)
			for (int a = 0; a < n; ++a) {
				const size_t f   = (size_t)i * n + a;
				double       sum = -chain->target[i][a];
				for (int b = 0; b < n; ++b)
					sum += chain->matrix[i][(size_t)a * n + b] * x[i][b];
				if (i > 0)
					sum -= chain->coupling[i - 1] * chain->scale[i - 1][a] * chain->scale[i][a] * x[i - 1][a];
				if (i + 1 < blocks)
					sum -= chain->coupling[i] * chain->scale[i][a] * chain->scale[i + 1][a] * x[i + 1][a];
				gradient[i][a] = sum;
				wrong[f]       = chain->free_set[f] ? x[i][a] < -tolerance_x : sum < -tolerance_gradient;
				if (wrong[f])
					++wrong_count, last_wrong = (int)f;
			}
		*left = wrong_count;
		if (!wrong_count)
			return 1;
		/* swap every wrong entry while that lowers their count, three more times when it doesn't; then one at a time */
		if (wrong_count < fewest) {
			fewest = wrong_count, tries_left = 3;
			for (size_t f = 0; f < (size_t)blocks * n; ++f)
				chain->free_set[f] ^= wrong[f];
		} else if (tries_left > 0) {
			--tries_left;
			for (size_t f = 0; f < (size_t)blocks * n; ++f)
				chain->free_set[f] ^= wrong[f];
		} else
			chain->free_set[last_wrong] = !chain->free_set[last_wrong];
	}
	return 0;
}

/* ---- ADMM, when the pivoting cycles ---- */

/* The chain's H + rho I factorised block by block, into `factor`. `coupling[i]`: per entry, block i's coupling to block
 * i + 1. Returns 0 if it fails. */
static int admm_factor(const Chain* chain, double rho, double** factor, double* const* coupling, double* column) {
	const int blocks = chain->blocks, n = chain->n;
	for (int i = 0; i < blocks; ++i) {
		memcpy(factor[i], chain->matrix[i], sizeof(double) * n * n);
		for (int j = 0; j < n; ++j)
			factor[i][(size_t)j * n + j] += rho;
		if (i > 0)
			for (int a = 0; a < n; ++a) {
				/* S_i -= C S_i-1^-1 C, column a of S_i-1^-1 */
				memset(column, 0, sizeof(double) * n);
				column[a] = 1.0;
				cholesky_solve(factor[i - 1], n, column);
				for (int b = 0; b < n; ++b)
					factor[i][(size_t)b * n + a] -= coupling[i - 1][b] * coupling[i - 1][a] * column[b];
			}
		if (!cholesky(factor[i], n))
			return 0;
	}
	return 1;
}

/* One ADMM step's x = (H + rho I)^-1 (g + rho (z - u)), along the chain and back. */
static void admm_solve(const Chain* chain, double rho, double* const* factor, double* const* coupling, double* const* z,
					   double* const* u, double** right, double** x, double* scratch) {
	const int blocks = chain->blocks, n = chain->n;
	for (int i = 0; i < blocks; ++i) {
		for (int j = 0; j < n; ++j)
			right[i][j] = chain->target[i][j] + rho * (z[i][j] - u[i][j]);
		if (i > 0) {
			memcpy(scratch, right[i - 1], sizeof(double) * n);
			cholesky_solve(factor[i - 1], n, scratch);
			for (int j = 0; j < n; ++j)
				right[i][j] += coupling[i - 1][j] * scratch[j];
		}
	}
	for (int i = blocks - 1; i >= 0; --i) {
		memcpy(x[i], right[i], sizeof(double) * n);
		if (i + 1 < blocks)
			for (int j = 0; j < n; ++j)
				x[i][j] += coupling[i][j] * x[i + 1][j];
		cholesky_solve(factor[i], n, x[i]);
	}
}

/* ADMM for the chain: x = (H + rho I)^-1 (g + rho (z - u)), z = max(x + u, 0), u += x - z, with rho balanced every 25
 * steps so that the two residuals stay within a factor 10 of each other. Returns the steps taken, 0 if the
 * factorisation failed; the answer in z. */
static int admm(Chain* chain, double** z) {
	const int blocks = chain->blocks, n = chain->n;
	double    rho      = 1.0;
	double**  factor   = malloc(sizeof(double*) * blocks);
	double**  coupling = malloc(sizeof(double*) * blocks);
	double**  x        = malloc(sizeof(double*) * blocks);
	double**  u        = malloc(sizeof(double*) * blocks);
	double**  right    = malloc(sizeof(double*) * blocks);
	double*   column   = malloc(sizeof(double) * n);
	double*   scratch  = malloc(sizeof(double) * n);
	for (int i = 0; i < blocks; ++i) {
		factor[i]   = malloc(sizeof(double) * n * n);
		coupling[i] = calloc(n, sizeof(double));
		if (i + 1 < blocks)
			for (int j = 0; j < n; ++j)
				coupling[i][j] = coupling_at(chain, i, j);
		x[i] = malloc(sizeof(double) * n), u[i] = calloc(n, sizeof(double)), right[i] = malloc(sizeof(double) * n);
		memset(z[i], 0, sizeof(double) * n);
	}
	int ok   = admm_factor(chain, rho, factor, coupling, column);
	int step = 0;
	for (; ok && step < 20000; ++step) {
		admm_solve(chain, rho, factor, coupling, z, u, right, x, scratch);
		double primal = 0, dual = 0, z_norm = 0, u_norm = 0;
		for (int i = 0; i < blocks; ++i)
			for (int j = 0; j < n; ++j) {
				const double next = fmax(x[i][j] + u[i][j], 0.0);
				dual += (next - z[i][j]) * (next - z[i][j]);
				z[i][j] = next;
				u[i][j] += x[i][j] - next;
				primal += (x[i][j] - next) * (x[i][j] - next);
				z_norm += next * next, u_norm += u[i][j] * u[i][j];
			}
		const double tolerance = 1e-9 * sqrt((double)blocks * n);
		if (sqrt(primal) < tolerance + 1e-7 * sqrt(z_norm) && rho * sqrt(dual) < tolerance + 1e-7 * rho * sqrt(u_norm))
			break;
		if (step % 25 == 24) {
			const double primal_residual = sqrt(primal), dual_residual = rho * sqrt(dual);
			const double change = primal_residual > 10 * dual_residual ? 2.0 : dual_residual > 10 * primal_residual ? 0.5 : 1.0;
			if (change != 1.0) {
				rho *= change;
				for (int i = 0; i < blocks; ++i)
					for (int j = 0; j < n; ++j)
						u[i][j] /= change;
				ok = admm_factor(chain, rho, factor, coupling, column);
			}
		}
	}
	for (int i = 0; i < blocks; ++i)
		free(factor[i]), free(coupling[i]), free(x[i]), free(u[i]), free(right[i]);
	free(factor), free(coupling), free(x), free(u), free(right), free(column), free(scratch);
	return ok ? step + 1 : 0;
}

/* ---- The joint solve ---- */

/* The chain from the blocks' matrices and targets, with the coupling added to their diagonals, scaled to a diagonal
 * of about 1. Returns the largest scaled target. */
static double build_chain(Chain* chain, double* const* matrices, double* const* targets) {
	const int blocks = chain->blocks, n = chain->n;
	double    trace  = 0;
	for (int i = 0; i < blocks; ++i) {
		memcpy(chain->matrix[i], matrices[i], sizeof(double) * n * n);
		const double coupled = (i > 0 ? chain->coupling[i - 1] : 0) + (i + 1 < blocks ? chain->coupling[i] : 0);
		for (int j = 0; j < n; ++j) {
			chain->matrix[i][(size_t)j * n + j] += coupled;
			trace += chain->matrix[i][(size_t)j * n + j];
		}
	}
	/* a tiny diagonal, so that blocks without data or smoothness (the light mix's unused columns) stay solvable */
	const double tiny    = 1e-13 * trace / ((double)blocks * n);
	double       largest = 0;
	for (int i = 0; i < blocks; ++i) {
		for (int j = 0; j < n; ++j) {
			chain->matrix[i][(size_t)j * n + j] += tiny;
			chain->scale[i][j] = 1.0 / sqrt(chain->matrix[i][(size_t)j * n + j]);
		}
		for (int a = 0; a < n; ++a)
			for (int b = 0; b < n; ++b)
				chain->matrix[i][(size_t)a * n + b] *= chain->scale[i][a] * chain->scale[i][b];
		for (int j = 0; j < n; ++j) {
			chain->target[i][j] = targets[i][j] * chain->scale[i][j];
			largest             = fmax(largest, fabs(chain->target[i][j]));
		}
	}
	return largest;
}

/* When the pivoting cycles: ADMM, then pivoting again from its zero entries. Returns 1 with the answer in x. */
static int pivot_after_admm(Chain* chain, double target_largest, double** x, double** gradient, uint8_t* wrong, int steps,
							double pivot_start) {
	const int    blocks = chain->blocks, n = chain->n;
	const double admm_start = now_s();
	double**     z          = malloc(sizeof(double*) * blocks);
	for (int i = 0; i < blocks; ++i)
		z[i] = malloc(sizeof(double) * n);
	const int admm_steps = admm(chain, z);
	for (int i = 0; i < blocks; ++i)
		for (int j = 0; j < n; ++j)
			chain->free_set[(size_t)i * n + j] = z[i][j] > 0;
	const double polish_start = now_s();
	int          polish_steps = 0, left = 0;
	int          ok           = pivot(chain, target_largest, x, gradient, wrong, 30, &polish_steps, &left);
	printf("JOINT %d blocks of %d: pivoting cycled (%d steps, %.1f s), ADMM %d steps (%.1f s), pivoting from its answer %s in %d steps "
		   "(%.1f s)\n",
		   blocks, n, steps, admm_start - pivot_start, admm_steps, polish_start - admm_start, ok ? "settled" : "didn't settle", polish_steps,
		   now_s() - polish_start);
	if (!ok && admm_steps > 0) {
		/* ADMM's answer, within its tolerance */
		for (int i = 0; i < blocks; ++i)
			memcpy(x[i], z[i], sizeof(double) * n);
		ok = 1;
		fprintf(stderr, "joint_nonnegative: pivoting cycled; ADMM's answer kept (%d steps; %d blocks of %d)\n", admm_steps, blocks, n);
	}
	for (int i = 0; i < blocks; ++i)
		free(z[i]);
	free(z);
	return ok;
}

int joint_nonnegative(int blocks, int n, double* const* matrices, double* const* targets, const double* coupling, double** out) {
	Chain chain      = { blocks, n };
	chain.matrix     = malloc(sizeof(double*) * blocks);
	chain.target     = malloc(sizeof(double*) * blocks);
	chain.scale      = malloc(sizeof(double*) * blocks);
	chain.factor     = malloc(sizeof(double*) * blocks);
	chain.free_index = malloc(sizeof(int*) * blocks);
	chain.free_count = calloc(blocks, sizeof(int));
	chain.coupling   = (double*)coupling;
	chain.free_set   = malloc((size_t)blocks * n);
	double** x        = malloc(sizeof(double*) * blocks);
	double** gradient = malloc(sizeof(double*) * blocks);
	for (int i = 0; i < blocks; ++i) {
		chain.matrix[i]     = malloc(sizeof(double) * n * n);
		chain.target[i]     = malloc(sizeof(double) * n);
		chain.scale[i]      = malloc(sizeof(double) * n);
		chain.factor[i]     = malloc(sizeof(double) * n * n);
		chain.free_index[i] = malloc(sizeof(int) * n);
		x[i] = malloc(sizeof(double) * n), gradient[i] = malloc(sizeof(double) * n);
	}
	const double target_largest = build_chain(&chain, matrices, targets);
	uint8_t*     wrong          = malloc((size_t)blocks * n);
	chain.failed_block          = -1;
	/* block principal pivoting from every entry free: on most problems it settles in a few steps */
	memset(chain.free_set, 1, (size_t)blocks * n);
	int          steps = 0, left = 0;
	const double start = now_s();
	int          ok    = pivot(&chain, target_largest, x, gradient, wrong, 20, &steps, &left);
	if (!ok && chain.failed_block < 0)
		ok = pivot_after_admm(&chain, target_largest, x, gradient, wrong, steps, start);
	for (int i = 0; i < blocks; ++i)
		for (int j = 0; j < n; ++j)
			out[i][j] = ok ? fmax(x[i][j], 0.0) * chain.scale[i][j] : 0.0;
	for (int i = 0; i < blocks; ++i)
		free(chain.matrix[i]), free(chain.target[i]), free(chain.scale[i]), free(chain.factor[i]), free(chain.free_index[i]), free(x[i]),
			free(gradient[i]);
	free(chain.matrix), free(chain.target), free(chain.scale), free(chain.factor), free(chain.free_index), free(chain.free_count);
	free(chain.free_set), free(x), free(gradient), free(wrong);
	if (!ok && chain.failed_block >= 0)
		fprintf(stderr, "joint_nonnegative: block %d of %d couldn't be factorised (%d unknowns each)\n", chain.failed_block, blocks, n);
	else if (!ok)
		fprintf(stderr, "joint_nonnegative: no solution (%d blocks of %d)\n", blocks, n);
	return ok;
}

/* ---- The tables ---- */

void smoothness_matrix(double* out, int n, int nu, int nv, int tables) {
	memset(out, 0, sizeof(double) * n * n);
	for (int t = 0; t < tables; ++t)
		for (int i = 0; i < nu; ++i)
			for (int j = 0; j < nv; ++j) {
				const int a = t * nu * nv + i * nv + j;
				/* the neighbours along u and along v */
				for (int along = 0; along < 2; ++along) {
					const int di = along == 0, dj = along == 1;
					if (i + di >= nu || j + dj >= nv)
						continue;
					const int b = t * nu * nv + (i + di) * nv + j + dj;
					out[(size_t)a * n + a] += 1, out[(size_t)b * n + b] += 1;
					out[(size_t)a * n + b] -= 1, out[(size_t)b * n + a] -= 1;
				}
			}
}

double column_size(const double* matrix, int n) {
	double* norms = malloc(sizeof(double) * (n ? n : 1));
	int     count = 0;
	for (int i = 0; i < n; ++i)
		if (matrix[(size_t)i * n + i] > 0)
			norms[count++] = sqrt(matrix[(size_t)i * n + i]);
	const double size = count ? median(norms, (size_t)count) : 1.0;
	free(norms);
	return size;
}

double fit_error(const double* matrix, const double* target, double energy, const double* x, int n) {
	double q = energy;
	for (int a = 0; a < n; ++a) {
		double hx = 0;
		for (int b = 0; b < n; ++b)
			hx += matrix[(size_t)a * n + b] * x[b];
		q += x[a] * hx - 2 * target[a] * x[a];
	}
	return sqrt(fmax(q, 0.0) / fmax(energy, 1e-30));
}

int solve_table(int frames, int n, double* const* matrices, double* const* targets, const double* scales, const double* smoothness,
				double smooth, double ridge, double joint, double** out) {
	double** with_terms = malloc(sizeof(double*) * frames);
	double*  coupling   = malloc(sizeof(double) * (frames > 1 ? frames - 1 : 1));
	for (int i = 0; i < frames; ++i) {
		const double scale = scales[i];
		with_terms[i]      = malloc(sizeof(double) * n * n);
		memcpy(with_terms[i], matrices[i], sizeof(double) * n * n);
		if (smoothness && smooth > 0)
			for (size_t e = 0; e < (size_t)n * n; ++e)
				with_terms[i][e] += smooth * smooth * scale * scale * smoothness[e];
		if (ridge > 0)
			for (int j = 0; j < n; ++j)
				with_terms[i][(size_t)j * n + j] += ridge * ridge * scale * scale;
		if (i + 1 < frames)
			coupling[i] = joint * joint * scale * scales[i + 1];
	}
	const int ok = joint_nonnegative(frames, n, with_terms, targets, coupling, out);
	for (int i = 0; i < frames; ++i)
		free(with_terms[i]);
	free(with_terms), free(coupling);
	return ok;
}
