/*
 * The object types whose pictures only the effects show. The flight view doesn't load their pictures
 * (assets.c), and the mod importer writes no atlas for an image group that only these types use. The
 * importer compiles this header too, which is why the list is inline here.
 */
#ifndef XWA_REMASTER_EFFECT_TYPES_H
#define XWA_REMASTER_EFFECT_TYPES_H

#include "xwa/assets/object_type.h"

/* Returns whether only the effects show the pictures of object type `object_type`. The effects read image
 * groups from the mod's atlas files or the original game's files, not from the flight view's images. These
 * are the explosion, spark and chaff types, whose objects the effects draw (XwaEffectLayers_Draws), and the
 * original game's trail and particle types, which the effects replace. The other explosion types (2007,
 * 2008, 3005, 3050, 3055 and 3100 to 3500) aren't listed: the flight view draws their pictures on glow
 * marks (glow_marks.c). */
static inline int XwaEffectTypes_OnlyEffectsShow(int object_type) {
	switch (object_type) {
		case OBJ_ExplosionTextureGroup2000:
		case OBJ_ExplosionTextureGroup2001:
		case OBJ_ExplosionTextureGroup2002:
		case OBJ_ExplosionTextureGroup2003:
		case OBJ_ExplosionTextureGroup2004:
		case OBJ_ExplosionTextureGroup2005:
		case OBJ_ExplosionTextureGroup2006:
		case OBJ_SparkTextureGroup3000:
		case OBJ_SparkTextureGroup3001:
		case OBJ_SparkTextureGroup3002:
		case OBJ_SparkTextureGroup3003:
		case OBJ_SparkTextureGroup3004:
		case OBJ_AnimationTextureGroup3006_Sprite000:
		case OBJ_ChaffTextureGroup5000:
		case OBJ_TrailTextureGroup21000_Sprite000:
		case OBJ_TrailTextureGroup21005:
		case OBJ_TrailTextureGroup21010:
		case OBJ_TrailTextureGroup21015:
		case OBJ_TrailTextureGroup21020:
		case OBJ_TrailTextureGroup21025:
		case OBJ_ParticleTextureGroup22000:
		case OBJ_ParticleTextureGroup22003:
		case OBJ_ParticleTextureGroup22005:
		case OBJ_ParticleTextureGroup22007:
			return 1;
		default:
			return 0;
	}
}

#endif
