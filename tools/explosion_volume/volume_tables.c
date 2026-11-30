/*
 * An explosion volume's fitted tables (volume_tables.h).
 */
#include "volume_tables.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "tool_text.h"

const double SHADOW_STRENGTH[SHADOW_STRENGTHS] = { 0.0625, 0.125, 0.25, 0.5, 1.0, 2.0 };
const double PHASE_ASYMMETRY[PHASE_FUNCTIONS]  = { -0.3, 0.0, 0.3, 0.6 };

int read_table_axes(const char* dir, TableAxes* axes) {
	char path[1024];
	snprintf(path, sizeof path, "%s/axes.json", dir);
	char* json = read_file(path, NULL);
	if (!json)
		return 0;
	axes->temperature_offset = json_number_at(json, "temperature_offset", 0);
	axes->temperature_top    = json_number_at(json, "temperature_top", 0);
	axes->flames_top         = json_number_at(json, "flames_top", 0);
	axes->density_top        = json_number_at(json, "density_top", 0);
	axes->density_over_asset = strstr(json, "\"asset\"") != NULL;
	axes->glow_albedo        = json_number_at(json, "glow_albedo", 0) == 1;
	for (int b = 0; b < GLOW_BLURS; ++b)
		axes->glow_m[b] = json_number_at(json, "glow_m", b);
	free(json);
	return 1;
}

double henyey_greenstein(double g, double c) {
	return (1 - g * g) / (4 * M_PI * pow(1 + g * g - 2 * g * c, 1.5));
}

double temperature_coordinate(const TableAxes* axes, double temperature) {
	const double c = log2(1.0 + fmax(temperature, 0.0) / axes->temperature_offset) / log2(1.0 + axes->temperature_top / axes->temperature_offset);
	return fmin(fmax(c, 0.0), 1.0) * (TABLE_TEMPERATURES - 1);
}

double flames_coordinate(const TableAxes* axes, double flames) {
	return fmin(fmax(flames / axes->flames_top, 0.0), 1.0) * (TABLE_FLAMES - 1);
}

double density_coordinate(double density) {
	return fmin(fmax(density, 0.0), 1.0) * (TABLE_DENSITIES - 1);
}

void bilinear_cells(double u, double v, int nu, int nv, int cell[4], double weight[4]) {
	int iu = (int)floor(u), iv = (int)floor(v);
	iu = iu > nu - 2 ? nu - 2 : iu;
	iv = iv > nv - 2 ? nv - 2 : iv;
	const double fu = u - iu, fv = v - iv;
	cell[0] = iu * nv + iv, weight[0] = (1 - fu) * (1 - fv);
	cell[1] = (iu + 1) * nv + iv, weight[1] = fu * (1 - fv);
	cell[2] = iu * nv + iv + 1, weight[2] = (1 - fu) * fv;
	cell[3] = (iu + 1) * nv + iv + 1, weight[3] = fu * fv;
}
