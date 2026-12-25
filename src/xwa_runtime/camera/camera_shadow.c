#include "xwa_runtime/camera/camera_shadow.h"

#include "xwa/render/renderer.h"

#include <math.h>
#include <stddef.h>

static double s_shadow[9];
static int s_shadowSource[9];
static int s_shadowValid;
static double s_savedShadow[9];
static int s_savedShadowSource[9];
static int s_savedShadowValid;
static float s_savedViewMtx[9];
/* The shadow that the camera builder is making. */
static double s_building[9];

/* Mirror of FVIEW_calcrotatemove's basis construction. */
static void XwaCameraShadow_RotMove(double m[9], int16_t angleA, int16_t angleB) {
	static const double angleScale = 6.283185307179586 / 65536.0;
	double angC;
	double angB;
	double cosNegB;
	double sinNegB;
	double cosC;
	double sinC;

	angC = (double)(uint16_t)(0xc000 - angleA) * angleScale;
	angB = (double)(uint16_t)(int16_t)-angleB * angleScale;
	cosNegB = cos(angB);
	sinNegB = sin(angB);
	cosC = cos(angC);
	sinC = sin(angC);

	m[0] = cosNegB;
	m[1] = sinNegB;
	m[2] = 0.0;
	m[3] = -sinNegB * sinC;
	m[4] = cosNegB * sinC;
	m[5] = -cosC;
	m[6] = -sinNegB * cosC;
	m[7] = cosNegB * cosC;
	m[8] = sinC;
}

/* Mirror of FVIEW_transformaxes: rotate the basis rows about a unit axis. */
static void XwaCameraShadow_RotateAxes(double m[9], double ax, double ay, double az, int16_t angleQ16) {
	static const double angleScale = 6.283185307179586 / 65536.0;
	double c;
	double s;
	double omc;
	double r00, r01, r02, r10, r11, r12, r20, r21, r22;
	int i;

	if (angleQ16 == 0) {
		return;
	}

	c = cos((double)(uint16_t)angleQ16 * angleScale);
	s = sin((double)(uint16_t)angleQ16 * angleScale);
	omc = 1.0 - c;

	r00 = c + omc * ax * ax;
	r01 = az * s + omc * ay * ax;
	r02 = -ay * s + omc * az * ax;
	r10 = -az * s + omc * ay * ax;
	r11 = c + omc * ay * ay;
	r12 = ax * s + omc * az * ay;
	r20 = ay * s + omc * az * ax;
	r21 = -ax * s + omc * az * ay;
	r22 = c + omc * az * az;

	for (i = 0; i < 9; i += 3) {
		double ox = m[i];
		double oy = m[i + 1];
		double oz = m[i + 2];

		m[i] = r20 * oz + r10 * oy + r00 * ox;
		m[i + 1] = r21 * oz + r11 * oy + r01 * ox;
		m[i + 2] = r22 * oz + r12 * oy + r02 * ox;
	}
}

/* Mirror of the calcrotateorient rotations applied by the camera builders. */
static void XwaCameraShadow_RotOrient(double m[9], Q16Angle angleC, Q16Angle angleD,
									  ObjectRecord* objRecord) {
	XwaCameraShadow_RotateAxes(m, m[3], m[4], m[5], (int16_t)angleD);
	XwaCameraShadow_RotateAxes(m, m[6], m[7], m[8], (int16_t)angleC);
	if (objRecord != NULL && objRecord->mobj != NULL && objRecord->mobj->spinAngleQ16 != 0) {
		XwaCameraShadow_RotateAxes(m, objRecord->mobj->spinAxisX, objRecord->mobj->spinAxisY,
								   objRecord->mobj->spinAxisZ, objRecord->mobj->spinAngleQ16);
	}
}

static void XwaCameraShadow_CopyCamMat(int rows[9]) {
	rows[0] = g_camMatR0_X;
	rows[1] = g_camMatR0_Y;
	rows[2] = g_camMatR0_Z;
	rows[3] = g_camMatR1_X;
	rows[4] = g_camMatR1_Y;
	rows[5] = g_camMatR1_Z;
	rows[6] = g_camMatR2_X;
	rows[7] = g_camMatR2_Y;
	rows[8] = g_camMatR2_Z;
}

/* The shadow belongs to the current camera only when the Q15 matrices match
   exactly. The target inset and padlock cameras can be very close to the main
   camera, so a match within a tolerance could use the shadow of the wrong
   camera. */
static int XwaCameraShadow_MatchesCamMat(void) {
	return s_shadowValid && s_shadowSource[0] == g_camMatR0_X && s_shadowSource[1] == g_camMatR0_Y &&
		   s_shadowSource[2] == g_camMatR0_Z && s_shadowSource[3] == g_camMatR1_X &&
		   s_shadowSource[4] == g_camMatR1_Y && s_shadowSource[5] == g_camMatR1_Z &&
		   s_shadowSource[6] == g_camMatR2_X && s_shadowSource[7] == g_camMatR2_Y &&
		   s_shadowSource[8] == g_camMatR2_Z;
}

static void XwaCameraShadow_WriteViewMtx(void) {
	g_viewMtx00 = (float)s_shadow[0];
	g_viewMtx01 = (float)s_shadow[1];
	g_viewMtx02 = (float)s_shadow[2];
	g_viewMtx10 = (float)s_shadow[3];
	g_viewMtx11 = (float)s_shadow[4];
	g_viewMtx12 = (float)s_shadow[5];
	g_viewMtx20 = (float)s_shadow[6];
	g_viewMtx21 = (float)s_shadow[7];
	g_viewMtx22 = (float)s_shadow[8];
}

static void XwaCameraShadow_CopyViewMtx(float rows[9]) {
	rows[0] = g_viewMtx00;
	rows[1] = g_viewMtx01;
	rows[2] = g_viewMtx02;
	rows[3] = g_viewMtx10;
	rows[4] = g_viewMtx11;
	rows[5] = g_viewMtx12;
	rows[6] = g_viewMtx20;
	rows[7] = g_viewMtx21;
	rows[8] = g_viewMtx22;
}

static void XwaCameraShadow_RestoreViewMtx(const float rows[9]) {
	g_viewMtx00 = rows[0];
	g_viewMtx01 = rows[1];
	g_viewMtx02 = rows[2];
	g_viewMtx10 = rows[3];
	g_viewMtx11 = rows[4];
	g_viewMtx12 = rows[5];
	g_viewMtx20 = rows[6];
	g_viewMtx21 = rows[7];
	g_viewMtx22 = rows[8];
}

void XwaCameraShadow_SaveForViewport(void) {
	int i;

	for (i = 0; i < 9; ++i) {
		s_savedShadow[i] = s_shadow[i];
		s_savedShadowSource[i] = s_shadowSource[i];
	}
	s_savedShadowValid = s_shadowValid;
	XwaCameraShadow_CopyViewMtx(s_savedViewMtx);
}

void XwaCameraShadow_RestoreForViewport(void) {
	int i;

	for (i = 0; i < 9; ++i) {
		s_shadow[i] = s_savedShadow[i];
		s_shadowSource[i] = s_savedShadowSource[i];
	}
	s_shadowValid = s_savedShadowValid;
	if (!XwaCameraShadow_MatchesCamMat()) {
		s_shadowValid = 0;
	}
	/* Other code can write g_viewMtx directly. Restore the saved floats as they
	   were, so that a camera without a shadow isn't rounded again through
	   Q15. */
	XwaCameraShadow_RestoreViewMtx(s_savedViewMtx);
}

void XwaCameraShadow_CopyRows(float rows[9]) {
	int i;

	if (XwaCameraShadow_MatchesCamMat()) {
		for (i = 0; i < 9; ++i) {
			rows[i] = (float)s_shadow[i];
		}
		return;
	}

	rows[0] = (float)g_camMatR0_X * (1.0f / 32768.0f);
	rows[1] = (float)g_camMatR0_Y * (1.0f / 32768.0f);
	rows[2] = (float)g_camMatR0_Z * (1.0f / 32768.0f);
	rows[3] = (float)g_camMatR1_X * (1.0f / 32768.0f);
	rows[4] = (float)g_camMatR1_Y * (1.0f / 32768.0f);
	rows[5] = (float)g_camMatR1_Z * (1.0f / 32768.0f);
	rows[6] = (float)g_camMatR2_X * (1.0f / 32768.0f);
	rows[7] = (float)g_camMatR2_Y * (1.0f / 32768.0f);
	rows[8] = (float)g_camMatR2_Z * (1.0f / 32768.0f);
}

void XwaCameraShadow_Begin(int16_t rollQ16, int16_t pitchQ16, int16_t yawQ16, int angle25Q16,
						   ObjectRecord* objRecord) {
	XwaCameraShadow_RotMove(s_building, pitchQ16, yawQ16);
	XwaCameraShadow_RotOrient(s_building, (Q16Angle)rollQ16, (Q16Angle)angle25Q16, objRecord);
	s_building[3] = -s_building[3];
	s_building[4] = -s_building[4];
	s_building[5] = -s_building[5];
	s_building[6] = -s_building[6];
	s_building[7] = -s_building[7];
	s_building[8] = -s_building[8];
}

void XwaCameraShadow_Turn(int16_t pitchQ16, int16_t yawQ16) {
	double axis[3];

	axis[0] = s_building[3];
	axis[1] = s_building[4];
	axis[2] = s_building[5];
	XwaCameraShadow_RotateAxes(s_building, s_building[0], s_building[1], s_building[2], pitchQ16);
	XwaCameraShadow_RotateAxes(s_building, axis[0], axis[1], axis[2], yawQ16);
}

void XwaCameraShadow_Store(void) {
	int i;

	for (i = 0; i < 9; ++i) {
		s_shadow[i] = s_building[i];
	}
	XwaCameraShadow_CopyCamMat(s_shadowSource);
	s_shadowValid = 1;
	XwaCameraShadow_WriteViewMtx();
}

void XwaCameraShadow_ComputeObjectViewMatrix(void) {
	if (XwaCameraShadow_MatchesCamMat()) {
		g_objViewMatF_R0_X =
			(float)(((double)g_curMatR0_X * s_shadow[0] + (double)g_curMatR0_Y * s_shadow[1] +
					 (double)g_curMatR0_Z * s_shadow[2]) *
					(1.0 / 32768.0));
		g_objViewMatF_R0_Y =
			(float)(((double)g_curMatR0_X * s_shadow[3] + (double)g_curMatR0_Y * s_shadow[4] +
					 (double)g_curMatR0_Z * s_shadow[5]) *
					(1.0 / 32768.0));
		g_objViewMatF_R0_Z =
			(float)(((double)g_curMatR0_X * s_shadow[6] + (double)g_curMatR0_Y * s_shadow[7] +
					 (double)g_curMatR0_Z * s_shadow[8]) *
					(1.0 / 32768.0));
		g_objViewMatF_R1_X =
			(float)(((double)g_curMatR2_X * s_shadow[0] + (double)g_curMatR2_Y * s_shadow[1] +
					 (double)g_curMatR2_Z * s_shadow[2]) *
					(1.0 / 32768.0));
		g_objViewMatF_R1_Y =
			(float)(((double)g_curMatR2_X * s_shadow[3] + (double)g_curMatR2_Y * s_shadow[4] +
					 (double)g_curMatR2_Z * s_shadow[5]) *
					(1.0 / 32768.0));
		g_objViewMatF_R1_Z =
			(float)(((double)g_curMatR2_X * s_shadow[6] + (double)g_curMatR2_Y * s_shadow[7] +
					 (double)g_curMatR2_Z * s_shadow[8]) *
					(1.0 / 32768.0));
		g_objViewMatF_R2_X =
			(float)(((double)g_curMatR1_X * s_shadow[0] + (double)g_curMatR1_Y * s_shadow[1] +
					 (double)g_curMatR1_Z * s_shadow[2]) *
					(1.0 / 32768.0));
		g_objViewMatF_R2_Y =
			(float)(((double)g_curMatR1_X * s_shadow[3] + (double)g_curMatR1_Y * s_shadow[4] +
					 (double)g_curMatR1_Z * s_shadow[5]) *
					(1.0 / 32768.0));
		g_objViewMatF_R2_Z =
			(float)(((double)g_curMatR1_X * s_shadow[6] + (double)g_curMatR1_Y * s_shadow[7] +
					 (double)g_curMatR1_Z * s_shadow[8]) *
					(1.0 / 32768.0));
	}
}
