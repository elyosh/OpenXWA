// FLAGS: XWA /O2 /Og- /Oi-

#include "xwa/audio/imuse/imuse.h"

#ifdef XWA_MODERN
#include "aeron/log.h"
#endif

#include <stdlib.h>
#include <string.h>

// GLOBAL: XWA 0x5AB9C8
static const signed char g_vimaStepAdjust4[8] = { -1, 4, -1, 4, 0, 0, 0, 0 };
// GLOBAL: XWA 0x5AB9D0
static const signed char g_vimaStepAdjust5[8] = { -1, -1, 2, 6, -1, -1, 2, 6 };
// GLOBAL: XWA 0x5AB9D8
static const signed char g_vimaStepAdjust6[16] = { -1, -1, -1, -1, 1, 2, 4, 6, -1, -1, -1, -1, 1, 2, 4, 6 };
// GLOBAL: XWA 0x5AB9E8
static const signed char g_vimaStepAdjust7[32] = { -1, -1, -1, -1, -1, -1, -1, -1, 1, 1, 1, 2, 2, 4, 5, 6,
												   -1, -1, -1, -1, -1, -1, -1, -1, 1, 1, 1, 2, 2, 4, 5, 6 };
// GLOBAL: XWA 0x5ABA08
static const signed char g_vimaStepAdjust8[64] = {
	-1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, 1,  1,  1,  1,  1,  2,
	2,  2,  2,  4,  4,  4,  5,  5,  6,  6,  -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1,
	-1, -1, -1, -1, 1,  1,  1,  1,  1,  2,  2,  2,  2,  4,  4,  4,  5,  5,  6,  6,
};
// GLOBAL: XWA 0x5ABA48
static const signed char g_vimaStepAdjust9[128] = {
	-1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1,
	-1, -1, -1, -1, -1, -1, 1,  1,  1,  1,  1,  1,  1,  1,  1,  1,  2,  2,  2,  2,  2,  2,  2,  2,  4,  4,
	4,  4,  4,  4,  5,  5,  5,  5,  6,  6,  6,  6,  -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1,
	-1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, 1,  1,  1,  1,  1,  1,  1,  1,
	1,  1,  2,  2,  2,  2,  2,  2,  2,  2,  4,  4,  4,  4,  4,  4,  5,  5,  5,  5,  6,  6,  6,  6,
};

// GLOBAL: XWA 0x5ABAC8
const unsigned short g_vimaStepTable[92] = {
	7,     8,     9,     10,    11,    12,   13,    14,    16,    17,    19,    21,    23,    25,
	28,    31,    34,    37,    41,    45,   50,    55,    60,    66,    73,    80,    88,    97,
	107,   118,   130,   143,   157,   173,  190,   209,   230,   253,   279,   307,   337,   371,
	408,   449,   494,   544,   598,   658,  724,   796,   876,   963,   1060,  1166,  1282,  1411,
	1552,  1707,  1878,  2066,  2272,  2499, 2749,  3024,  3327,  3660,  4026,  4428,  4871,  5358,
	5894,  6484,  7132,  7845,  8630,  9493, 10442, 11487, 12635, 13899, 15289, 16818, 18500, 20350,
	22385, 24623, 27086, 29794, 32767, 0,    0,     0,
};
// GLOBAL: XWA 0x5ABB80
const unsigned char g_vimaCodeBits[96] = {
	4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4,
	4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 6, 6, 6, 6, 6,
	6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 0, 0, 0, 0, 0, 0, 0,
};
// GLOBAL: XWA 0x605788
const signed char* g_vimaStepAdjust[8] = {
	NULL,
	NULL,
	g_vimaStepAdjust4,
	g_vimaStepAdjust5,
	g_vimaStepAdjust6,
	g_vimaStepAdjust7,
	g_vimaStepAdjust8,
	g_vimaStepAdjust9,
};
// GLOBAL: XWA 0x786088
unsigned short g_vimaDecodeTable[89][64];
// GLOBAL: XWA 0x788D08
int g_vimaTableInit;

// FUNCTION: XWA 0x59323C
unsigned int ImReadBE16(const unsigned char* p) {
	unsigned int value;

	value = 0;
	value |= *p++;
	value <<= 8;
	value |= *p;
	return value;
}

// FUNCTION: XWA 0x5931B8
int ImReadBE32(const unsigned char* p) {
	unsigned int value;

	value = 0;
	value |= *p++;
	value <<= 8;
	value |= *p++;
	value <<= 8;
	value |= *p++;
	value <<= 8;
	value |= *p;
	return (int)value;
}

// FUNCTION: XWA 0x59327E
void ImWriteBE32(unsigned char* p, int value) {
	*p++ = (unsigned char)((value >> 24) & 0xff);
	*p++ = (unsigned char)((value >> 16) & 0xff);
	*p++ = (unsigned char)((value >> 8) & 0xff);
	*p++ = (unsigned char)(value & 0xff);
}

#pragma pack(push, 1)
typedef struct ImIndySoundHeader {
	char tag[6];
	int sampleRate;
	int bitsPerSample;
	int channels;
	int dataSize;
	int syncSize;
} ImIndySoundHeader;

typedef struct ImWaveFormatChunk {
	int size;
	short formatTag;
	short channels;
	int sampleRate;
	int averageBytesPerSecond;
	short blockAlign;
	short bitsPerSample;
} ImWaveFormatChunk;

typedef struct ImLittleEndianChunk {
	char tag[4];
	int size;
} ImLittleEndianChunk;

typedef struct ImMcmpHeader {
	char tag[4];
	unsigned short blockCount;
} ImMcmpHeader;

typedef struct ImBigEndianValue {
	unsigned int value;
} ImBigEndianValue;

typedef struct ImBigEndianChunk {
	char tag[4];
	unsigned int size;
} ImBigEndianChunk;

typedef struct ImImusHeader {
	char tag[4];
	unsigned int fileSize;
	char mapTag[4];
	unsigned int formatLength;
	char formatTag[4];
} ImImusHeader;

typedef struct ImImusFormat {
	unsigned int bitsPerSample;
	unsigned int sampleRate;
	unsigned int channels;
} ImImusFormat;

typedef struct ImAiffCommonChunk {
	unsigned int size;
	unsigned char channelsHigh;
	unsigned char channels;
	unsigned int sampleFrames;
	unsigned char bitsPerSampleHigh;
	unsigned char bitsPerSample;
	unsigned char sampleRateExponentHigh;
	unsigned char sampleRateExponent;
} ImAiffCommonChunk;
#pragma pack(pop)

typedef char im_indy_sound_header_size[(sizeof(ImIndySoundHeader) == 26) ? 1 : -1];
typedef char im_wave_format_chunk_size[(sizeof(ImWaveFormatChunk) == 20) ? 1 : -1];
typedef char im_little_endian_chunk_size[(sizeof(ImLittleEndianChunk) == 8) ? 1 : -1];
typedef char im_mcmp_header_size[(sizeof(ImMcmpHeader) == 6) ? 1 : -1];
typedef char im_big_endian_value_size[(sizeof(ImBigEndianValue) == 4) ? 1 : -1];
typedef char im_big_endian_chunk_size[(sizeof(ImBigEndianChunk) == 8) ? 1 : -1];
typedef char im_imus_header_size[(sizeof(ImImusHeader) == 20) ? 1 : -1];
typedef char im_imus_format_size[(sizeof(ImImusFormat) == 12) ? 1 : -1];
typedef char im_aiff_common_chunk_size[(sizeof(ImAiffCommonChunk) == 14) ? 1 : -1];

// FUNCTION: XWA 0x587700
char* ImParseSoundHeader(char* src, int* pFormat, int* pSampleRate, int* pBitsPerSample, int* pChannels,
						 int* pField6, int* pDataSize, void** pSyncData, int* pSyncSize) {
	int insideMcmp;

	insideMcmp = 0;
	if (pFormat) {
		*pFormat = 0;
	}
	if (!src) {
		return NULL;
	}
	if (pSyncData) {
		*pSyncData = NULL;
	}
	if (pSyncSize) {
		*pSyncSize = 0;
	}

	if (memcmp(src, "MCMP", 4u) == 0) {
		int mcmpSize;

		mcmpSize = (((int)((const ImMcmpHeader*)src)->blockCount & 0xff) << 8) |
				   ((int)((const ImMcmpHeader*)src)->blockCount >> 8);
		src += 9 * mcmpSize + 6;
		mcmpSize = (((int)((const unsigned short*)src)[0] & 0xff) << 8) |
				   ((int)((const unsigned short*)src)[0] >> 8);
		src += mcmpSize + 2;
		insideMcmp = 1;
	}

	if (memcmp(src, "INDYWV", 6u) == 0) {
		int syncSize;

		syncSize = 0;
		if (pFormat) {
			*pFormat = 6;
		}
		if (pSampleRate) {
			*pSampleRate = ((const ImIndySoundHeader*)src)->sampleRate;
		}
		if (pBitsPerSample) {
			*pBitsPerSample = ((const ImIndySoundHeader*)src)->bitsPerSample;
		}
		if (pChannels) {
			*pChannels = ((const ImIndySoundHeader*)src)->channels;
		}
		if (pField6) {
			*pField6 = ((const ImIndySoundHeader*)src)->dataSize;
		}
		if (pDataSize) {
			*pDataSize = ((const ImIndySoundHeader*)src)->dataSize;
		}
		if (pSyncData && pSyncSize) {
			syncSize = ((const ImIndySoundHeader*)src)->syncSize;
			*pSyncSize = syncSize;
			if (*pSyncSize) {
				*pSyncData = src + 26;
			} else {
				*pSyncData = NULL;
			}
		}
		return src + syncSize + 26;
	} else if (memcmp(src, "RIFF", 4u) == 0) {
		char* riffEnd;

		riffEnd = src + ((const ImLittleEndianChunk*)src)->size + 8;
		if (memcmp(src + 8, "WAVEfmt ", 8u) != 0) {
			return NULL;
		}
		if (((const ImWaveFormatChunk*)(src + 16))->formatTag != 1) {
			return NULL;
		}
		{
			int chunkSize;

			if (pFormat) {
				if (insideMcmp) {
					*pFormat = 4;
				} else {
					*pFormat = 3;
				}
			}
			src += 16;
			chunkSize = ((const ImWaveFormatChunk*)src)->size;
			if (pSampleRate) {
				*pSampleRate = ((const ImWaveFormatChunk*)src)->sampleRate;
			}
			if (pBitsPerSample) {
				*pBitsPerSample = ((const ImWaveFormatChunk*)src)->bitsPerSample;
			}
			if (pChannels) {
				*pChannels = ((const ImWaveFormatChunk*)src)->channels;
			}
			if (pField6) {
				*pField6 = 1;
			}

			do {
				src += chunkSize + 8;
				chunkSize = ((const ImLittleEndianChunk*)(src - 4))->size;
				if (memcmp(src - 4, "sync", 4u) == 0 && pSyncData && pSyncSize) {
					*pSyncData = src + 4;
					*pSyncSize = chunkSize;
				}
			} while (src < riffEnd && memcmp(src - 4, "data", 4u) != 0);

			if (src < riffEnd) {
				if (pDataSize) {
					*pDataSize = chunkSize;
				}
				return src + 4;
			}
			return NULL;
		}
	} else if (memcmp(src, "iMUS", 4u) == 0) {
		int formatLength;

		formatLength = (int)((((const ImImusHeader*)src)->formatLength >> 24) |
							 ((((const ImImusHeader*)src)->formatLength >> 8) & 0xff00u) |
							 ((((const ImImusHeader*)src)->formatLength & 0xff00u) << 8) |
							 (((const ImImusHeader*)src)->formatLength << 24));
		if (memcmp(src + 16, "FRMT", 4u) != 0) {
			return NULL;
		}

		if (pFormat) {
			if (insideMcmp) {
				*pFormat = 2;
			} else {
				*pFormat = 1;
			}
		}
		src += 32;
		if (pBitsPerSample) {
			*pBitsPerSample = (int)((((const ImImusFormat*)src)->bitsPerSample >> 24) |
									((((const ImImusFormat*)src)->bitsPerSample >> 8) & 0xff00u) |
									((((const ImImusFormat*)src)->bitsPerSample & 0xff00u) << 8) |
									(((const ImImusFormat*)src)->bitsPerSample << 24));
		}
		if (pSampleRate) {
			*pSampleRate = (int)((((const ImImusFormat*)src)->sampleRate >> 24) |
								 ((((const ImImusFormat*)src)->sampleRate >> 8) & 0xff00u) |
								 ((((const ImImusFormat*)src)->sampleRate & 0xff00u) << 8) |
								 (((const ImImusFormat*)src)->sampleRate << 24));
		}
		if (pChannels) {
			*pChannels = (int)((((const ImImusFormat*)src)->channels >> 24) |
							   ((((const ImImusFormat*)src)->channels >> 8) & 0xff00u) |
							   ((((const ImImusFormat*)src)->channels & 0xff00u) << 8) |
							   (((const ImImusFormat*)src)->channels << 24));
		}
		if (pField6) {
			*pField6 = 1;
		}
		if (pDataSize) {
			*pDataSize =
				(int)(((const ImBigEndianValue*)(src + formatLength - 12))->value >> 24 |
					  ((((const ImBigEndianValue*)(src + formatLength - 12))->value >> 8) & 0xff00u) |
					  ((((const ImBigEndianValue*)(src + formatLength - 12))->value & 0xff00u) << 8) |
					  (((const ImBigEndianValue*)(src + formatLength - 12))->value << 24));
		}
		return src + formatLength - 8;
	} else if (insideMcmp) {
		return NULL;
	} else if (memcmp(src, "FORM", 4u) == 0) {
		char* formEnd;

		formEnd = src +
				  (int)((((const ImBigEndianChunk*)src)->size >> 24) |
						((((const ImBigEndianChunk*)src)->size >> 8) & 0xff00u) |
						((((const ImBigEndianChunk*)src)->size & 0xff00u) << 8) |
						(((const ImBigEndianChunk*)src)->size << 24)) +
				  8;
		if (memcmp(src + 8, "AIFFCOMM", 8u) != 0) {
			return NULL;
		}
		{
			int aiffChunkSize;

			if (pFormat) {
				*pFormat = 5;
			}
			src += 16;
			aiffChunkSize = (int)((((const ImAiffCommonChunk*)src)->size >> 24) |
								  ((((const ImAiffCommonChunk*)src)->size >> 8) & 0xff00u) |
								  ((((const ImAiffCommonChunk*)src)->size & 0xff00u) << 8) |
								  (((const ImAiffCommonChunk*)src)->size << 24));
			if (pSampleRate) {
				int sampleRate;

				if (((const ImAiffCommonChunk*)src)->sampleRateExponent == 14) {
					sampleRate = 44100;
				} else {
					sampleRate = ((const ImAiffCommonChunk*)src)->sampleRateExponent != 12 ? 22050 : 11025;
				}
				*pSampleRate = sampleRate;
			}
			if (pBitsPerSample) {
				*pBitsPerSample = ((const ImAiffCommonChunk*)src)->bitsPerSample;
			}
			if (pChannels) {
				*pChannels = ((const ImAiffCommonChunk*)src)->channels;
			}
			if (pField6) {
				*pField6 = 0;
			}

			do {
				src += aiffChunkSize + 8;
				aiffChunkSize = (int)((((const ImBigEndianValue*)src)->value >> 24) |
									  ((((const ImBigEndianValue*)src)->value >> 8) & 0xff00u) |
									  ((((const ImBigEndianValue*)src)->value & 0xff00u) << 8) |
									  (((const ImBigEndianValue*)src)->value << 24));
			} while (src < formEnd && memcmp(src - 4, "SSND", 4u) != 0);

			if (src < formEnd) {
				if (pDataSize) {
					*pDataSize = aiffChunkSize - 8;
				}
				return src + 12;
			}
			return NULL;
		}
	}

	return NULL;
}

// FUNCTION: XWA 0x588EBA
unsigned int ImCalcConvertedSize(int outFormat, unsigned int rate, unsigned int bits, unsigned int channels,
								 char* src) {
	int bitsPerSample;
	int halfOutput;
	{
		int compressedInput;
		int headerSize;
		{
			int format;
			unsigned int dataSize;
			{
				int sourceChannels;
				{
					int sampleRate;

					compressedInput = 0;
					halfOutput = 0;
#ifdef XWA_MODERN
					format = 0;
					sampleRate = 0;
					bitsPerSample = 0;
					sourceChannels = 0;
					dataSize = 0;
#endif

					ImParseSoundHeader(src, &format, &sampleRate, &bitsPerSample, &sourceChannels, NULL,
									   (int*)&dataSize, NULL, NULL);
					if (!sourceChannels) {
						sourceChannels = 1;
					}
					if ((unsigned int)sampleRate < 11025u) {
						sampleRate = 11025;
					}
					if ((unsigned int)bitsPerSample < 8u) {
						bitsPerSample = 8;
					}

					switch (format) {
						default:
							return 0;
						case 1:
						case 3:
						case 5:
							break;
						case 2:
						case 4:
							compressedInput = 1;
							break;
					}

					if (!rate) {
						rate = (unsigned int)sampleRate;
					}
					if (!bits) {
						bits = (unsigned int)bitsPerSample;
					}
					if (!channels) {
						channels = (unsigned int)sourceChannels;
					}

					switch (outFormat) {
						default:
							return 0;
						case 1:
							headerSize = 80;
							break;
						case 3:
							headerSize = 44;
							break;
						case 5:
							headerSize = 54;
							break;
						case 2:
							headerSize = 80;
							halfOutput = 1;
							break;
						case 4:
							headerSize = 44;
							halfOutput = 1;
							break;
					}

					if ((unsigned int)sampleRate != rate) {
						dataSize *= rate >> 10;
						dataSize /= (unsigned int)sampleRate >> 10;
					}
					if ((unsigned int)bitsPerSample != bits) {
						dataSize *= bits >> 3;
						dataSize /= (unsigned int)bitsPerSample >> 3;
					}
					if ((unsigned int)sourceChannels != channels) {
						dataSize *= channels;
						dataSize /= (unsigned int)sourceChannels;
					}
					if (halfOutput) {
						dataSize >>= 1;
					}
					return (unsigned int)headerSize + dataSize;
				}
			}
		}
	}
}

// FUNCTION: XWA 0x58896C
int ImEncodeSoundToMcmp(char* dst, char* src) {
	unsigned int headerBytes;
	unsigned int encodedSize;
	char* out;
	char* encodedDst;
	int format;
	int bitsPerSample;
	int channels;
	int field6;
	int dataSize;
	int16_t* samples;
	ImVimaState state;

	out = dst;
	samples = (int16_t*)ImParseSoundHeader(src, &format, NULL, &bitsPerSample, &channels, &field6, &dataSize,
										   NULL, NULL);
	if (!samples || bitsPerSample != 16) {
		return 0;
	}

	headerBytes = (unsigned int)((char*)samples - src);
	memcpy(out, "MCMP", 4u);
	out += 4;
	out[0] = 0;
	out[1] = 2;
	out += 2;

	*out++ = 0;
	ImWriteBE32((unsigned char*)out, (int)headerBytes);
	out += 4;
	ImWriteBE32((unsigned char*)out, (int)headerBytes);
	out += 4;

	*out++ = 1;
	ImWriteBE32((unsigned char*)out, dataSize);
	out[8] = 0;
	out[9] = 10;
	out += 10;

	memcpy(out, "NONE", 5u);
	out += 5;
	memcpy(out, "VIMA", 5u);
	out += 5;

	memcpy(out, src, (size_t)headerBytes);
	encodedDst = out + headerBytes;
	ImVimaResetState(&state);
	encodedSize = ImVimaEncode(&state, (unsigned char*)encodedDst, samples, (unsigned int)dataSize,
							   (unsigned int)channels);
	ImWriteBE32((unsigned char*)dst + 20, (int)encodedSize);
	return (int)(encodedDst + encodedSize - dst);
}

// FUNCTION: XWA 0x5891E5
int ImBuildSyncChunk(char* dst, char* pcmData, unsigned int sampleRate, unsigned char codeBaseA,
					 unsigned char codeBaseB, int windowDivisor, int bits, int channels, int alignFlag,
					 unsigned int pcmSize) {
	unsigned int historyIndex;
	int syncTime;
	int totalAbs;
	int totalCrossings;
	int maxPeak;
	unsigned int expectedCrossings;
	char* out;
	unsigned int i;
	unsigned int j;
	unsigned int windowSize;
	unsigned int offset;
	int maskA;
	int maskB;
	int lastCodeA;
	int lastCodeB;
	unsigned int timeStep;
	int history[30];

	out = dst;
	historyIndex = 0;
	syncTime = 0;
	totalAbs = 0;
	totalCrossings = 0;
	maxPeak = 0;
	expectedCrossings = 0;
	lastCodeA = -1;
	lastCodeB = -1;
	maskA = 0;
	maskB = 0;

	if (!pcmSize) {
#ifndef XWA_MODERN
		printf("File is corrupt %c\n", 7, 7, 7, 7, 7, 7, 7, 7, 7, 7);
#else
		Aeron_LogError("xwa.audio", "IMC file is corrupt");
#endif
		return 0;
	}
	if (!pcmData || bits != 16 || channels != 1) {
		return 0;
	}
	if (alignFlag) {
		++pcmData;
	}

	strcpy(dst, "SYNC");
	out = dst + 8;

	--codeBaseA;
	--codeBaseB;
	for (i = 0; i < 7; ++i) {
		maskA *= 2;
		maskB *= 2;
		if (codeBaseA) {
			maskA |= 1;
		}
		if (codeBaseB) {
			maskB |= 1;
		}
		codeBaseA >>= 1;
		codeBaseB >>= 1;
	}

	timeStep = 0x3e8000u / sampleRate;
	for (j = 2; j < pcmSize; j += 2) {
		int16_t prevSample;
		int16_t sample;

		prevSample = (int16_t)((unsigned int)(unsigned char)pcmData[j - 2] << 8);
		sample = (int16_t)((unsigned int)(unsigned char)pcmData[j] << 8);
		if (sample >= 0 && prevSample < 0) {
			++totalCrossings;
		}
		sample = (int16_t)abs(sample);
		if ((unsigned int)sample > (unsigned int)maxPeak) {
			maxPeak = sample;
		}
		totalAbs += sample;
	}
	totalAbs = (int)((unsigned int)totalAbs / (pcmSize >> 1));

	for (i = 0; i < 30; ++i) {
		history[i] = maxPeak;
	}

	windowSize = (unsigned int)(2 * windowDivisor) / sampleRate;
	expectedCrossings = (unsigned int)totalCrossings * windowSize / pcmSize;
	for (offset = 0; offset + windowSize <= pcmSize; offset += windowSize, pcmData += windowSize) {
		unsigned int windowPeak;
		int windowCrossings;
		int historyAverage;
		unsigned int hist;
		int ampScore;
		int crossScore;
		int clippedCrossScore;
		unsigned int clippedAmpScore;
		int codeHi;
		int codeLo;

		windowPeak = 0;
		windowCrossings = 0;
		totalAbs = 0;

		for (i = 2; i < windowSize; i += 2) {
			int16_t prevSample;
			int16_t sample;

			prevSample = (int16_t)((unsigned int)(unsigned char)pcmData[i - 2] << 8);
			sample = (int16_t)((unsigned int)(unsigned char)pcmData[i] << 8);
			if (sample >= 0 && prevSample < 0) {
				++windowCrossings;
			}
			sample = (int16_t)abs(sample);
			if ((unsigned int)sample > windowPeak) {
				windowPeak = (unsigned int)sample;
			}
			totalAbs += sample;
		}

		totalAbs = 0;
		for (hist = historyIndex; hist < historyIndex + 30; ++hist) {
			totalAbs += history[hist % 30];
		}
		historyAverage = (int)((unsigned int)totalAbs / 30u);
		if (!historyAverage) {
			++historyAverage;
		}
		if ((unsigned int)historyAverage < ((unsigned int)maxPeak >> 2)) {
			historyAverage = (int)((unsigned int)maxPeak >> 2);
		}

		history[historyIndex] = (int)windowPeak;
		historyIndex = (historyIndex + 1) % 30u;

		ampScore = (int)(60u * windowPeak / (unsigned int)historyAverage);
		crossScore = (int)(50u * (unsigned int)windowCrossings / (expectedCrossings + 1u));
		if (ampScore < 25) {
			crossScore = (ampScore * crossScore + (25 - ampScore) * 37) / 25;
		}

		if (crossScore < 100) {
			clippedCrossScore = crossScore;
		} else {
			clippedCrossScore = 100;
		}
		crossScore = clippedCrossScore;
		codeHi = 127 * crossScore / 100;

		if (ampScore < 100) {
			clippedAmpScore = (unsigned int)ampScore;
		} else {
			clippedAmpScore = 100;
		}
		ampScore = (int)clippedAmpScore;
		codeLo = 127 * ampScore / 100;
		codeHi &= maskA;
		codeLo &= maskB;

		if (codeHi != lastCodeA || codeLo != lastCodeB) {
			unsigned int syncValue;

			syncValue = ((unsigned int)syncTime & 0xffff0000u) | (((unsigned int)codeHi & 0x7fu) << 8) |
						((unsigned int)codeLo & 0x7fu);
			*(unsigned int*)out = syncValue;
			out += 4;
			lastCodeA = codeHi;
			lastCodeB = codeLo;
		}

		syncTime += (int)timeStep;
	}

	{
		unsigned int syncValue;
		int entryCount;

		syncValue = (unsigned int)syncTime & 0xffff0000u;
		*(unsigned int*)out = syncValue;
		out += 4;
		entryCount = (int)((out - dst) >> 2) - 2;
		out = dst + 4;
		*(int*)out = entryCount;
		return 4 * entryCount + 8;
	}
}

// GLOBAL: XWA 0x5ABBE0
static const unsigned char g_imMapTemplate0[10] = { 0x40, 0x0c, 0xac, 0x44, 0, 0, 0, 0, 0, 0 };
// GLOBAL: XWA 0x5ABBF0
static const unsigned char g_imMapTemplate1[10] = { 0x40, 0x0d, 0xac, 0x44, 0, 0, 0, 0, 0, 0 };
// GLOBAL: XWA 0x5ABC00
static const unsigned char g_imMapTemplate2[10] = { 0x40, 0x0e, 0xac, 0x44, 0, 0, 0, 0, 0, 0 };

// FUNCTION: XWA 0x587D9D
int ImBuildMap(void* dst, int formatType, unsigned int sampleRate, unsigned int bitsPerSample,
			   unsigned int channels, unsigned int dataSize, void* syncChunk) {
	char* out;
	unsigned int syncSize;

	out = (char*)dst;
	switch (formatType) {
		case 3:
			syncSize = 0;
			if (syncChunk) {
				syncSize = 4 * ((unsigned int*)syncChunk)[1] + 16;
			}
			memcpy(out, "RIFF", 4);
			out += 4;
			{
				unsigned int value = dataSize + syncSize + 36;
				*(unsigned int*)out = value;
				out += 4;
			}
			memcpy(out, "WAVEfmt ", 8);
			out += 8;
			{
				unsigned int value = 16;
				*(unsigned int*)out = value;
				out += 4;
			}
			{
				unsigned short value = 1;
				*(unsigned short*)out = value;
				out += 2;
			}
			{
				unsigned short value = (unsigned short)channels;
				*(unsigned short*)out = value;
				out += 2;
			}
			{
				unsigned int value = sampleRate;
				*(unsigned int*)out = value;
				out += 4;
			}
			{
				unsigned int value = sampleRate * (bitsPerSample >> 3) * channels;
				*(unsigned int*)out = value;
				out += 4;
			}
			{
				unsigned short value = (unsigned short)((bitsPerSample >> 3) * channels);
				*(unsigned short*)out = value;
				out += 2;
			}
			{
				unsigned short value = (unsigned short)bitsPerSample;
				*(unsigned short*)out = value;
				out += 2;
			}
			if (syncSize) {
				syncSize -= 8;
				memcpy(out, "sync", 4);
				out += 4;
				{
					unsigned int value = syncSize;
					*(unsigned int*)out = value;
					out += 4;
				}
				memcpy(out, syncChunk, syncSize);
				out += syncSize;
			}
			memcpy(out, "data", 4);
			out += 4;
			{
				unsigned int value = dataSize;
				*(unsigned int*)out = value;
				out += 4;
			}
			break;

		case 1:
			memcpy(out, "iMUS", 4);
			out += 4;
			{
				unsigned int value = dataSize + 80;
				value = (value >> 24) | ((value >> 8) & 0xff00) | ((value & 0xff00) << 8) | (value << 24);
				*(unsigned int*)out = value;
				out += 4;
			}
			memcpy(out, "MAP ", 4);
			out += 4;
			{
				unsigned int value = 56;
				value = (value >> 24) | ((value >> 8) & 0xff00) | ((value & 0xff00) << 8) | (value << 24);
				*(unsigned int*)out = value;
				out += 4;
			}
			memcpy(out, "FRMT", 4);
			out += 4;
			{
				unsigned int value = 20;
				value = (value >> 24) | ((value >> 8) & 0xff00) | ((value & 0xff00) << 8) | (value << 24);
				*(unsigned int*)out = value;
				out += 4;
			}
			{
				unsigned int value = 80;
				value = (value >> 24) | ((value >> 8) & 0xff00) | ((value & 0xff00) << 8) | (value << 24);
				*(unsigned int*)out = value;
				out += 4;
			}
			{
				unsigned int value = 0;
				value = (value >> 24) | ((value >> 8) & 0xff00) | ((value & 0xff00) << 8) | (value << 24);
				*(unsigned int*)out = value;
				out += 4;
			}
			{
				unsigned int value = bitsPerSample;
				value = (value >> 24) | ((value >> 8) & 0xff00) | ((value & 0xff00) << 8) | (value << 24);
				*(unsigned int*)out = value;
				out += 4;
			}
			{
				unsigned int value = sampleRate;
				value = (value >> 24) | ((value >> 8) & 0xff00) | ((value & 0xff00) << 8) | (value << 24);
				*(unsigned int*)out = value;
				out += 4;
			}
			{
				unsigned int value = channels;
				value = (value >> 24) | ((value >> 8) & 0xff00) | ((value & 0xff00) << 8) | (value << 24);
				*(unsigned int*)out = value;
				out += 4;
			}
			memcpy(out, "REGN", 4);
			out += 4;
			{
				unsigned int value = 8;
				value = (value >> 24) | ((value >> 8) & 0xff00) | ((value & 0xff00) << 8) | (value << 24);
				*(unsigned int*)out = value;
				out += 4;
			}
			{
				unsigned int value = 80;
				value = (value >> 24) | ((value >> 8) & 0xff00) | ((value & 0xff00) << 8) | (value << 24);
				*(unsigned int*)out = value;
				out += 4;
			}
			{
				unsigned int value = dataSize;
				value = (value >> 24) | ((value >> 8) & 0xff00) | ((value & 0xff00) << 8) | (value << 24);
				*(unsigned int*)out = value;
				out += 4;
			}
			memcpy(out, "STOP", 4);
			out += 4;
			{
				unsigned int value = 4;
				value = (value >> 24) | ((value >> 8) & 0xff00) | ((value & 0xff00) << 8) | (value << 24);
				*(unsigned int*)out = value;
				out += 4;
			}
			{
				unsigned int value = dataSize + 80;
				value = (value >> 24) | ((value >> 8) & 0xff00) | ((value & 0xff00) << 8) | (value << 24);
				*(unsigned int*)out = value;
				out += 4;
			}
			memcpy(out, "DATA", 4);
			out += 4;
			{
				unsigned int value = dataSize;
				value = (value >> 24) | ((value >> 8) & 0xff00) | ((value & 0xff00) << 8) | (value << 24);
				*(unsigned int*)out = value;
				out += 4;
			}
			break;

		case 5:
			memcpy(out, "FORM", 4);
			out += 4;
			{
				unsigned int value = dataSize + 54;
				value = (value >> 24) | ((value >> 8) & 0xff00) | ((value & 0xff00) << 8) | (value << 24);
				*(unsigned int*)out = value;
				out += 4;
			}
			memcpy(out, "AIFFCOMM", 8);
			out += 8;
			{
				unsigned int value = 18;
				value = (value >> 24) | ((value >> 8) & 0xff00) | ((value & 0xff00) << 8) | (value << 24);
				*(unsigned int*)out = value;
				out += 4;
			}
			{
				unsigned short value = (unsigned short)channels;
				value = (unsigned short)(((value & 0xff) << 8) | (value >> 8));
				*(unsigned short*)out = value;
				out += 2;
			}
			{
				unsigned int value = dataSize / ((bitsPerSample >> 3) * channels);
				value = (value >> 24) | ((value >> 8) & 0xff00) | ((value & 0xff00) << 8) | (value << 24);
				*(unsigned int*)out = value;
				out += 4;
			}
			{
				unsigned short value = (unsigned short)bitsPerSample;
				value = (unsigned short)(((value & 0xff) << 8) | (value >> 8));
				*(unsigned short*)out = value;
				out += 2;
			}
			switch (sampleRate) {
				case 11025:
					memcpy(out, g_imMapTemplate0, 10);
					break;
				case 44100:
					memcpy(out, g_imMapTemplate2, 10);
					break;
				default:
					memcpy(out, g_imMapTemplate1, 10);
					break;
			}
			out += 10;
			memcpy(out, "SSND", 4);
			out += 4;
			{
				unsigned int value = dataSize + 8;
				value = (value >> 24) | ((value >> 8) & 0xff00) | ((value & 0xff00) << 8) | (value << 24);
				*(unsigned int*)out = value;
				out += 4;
			}
			{
				unsigned int value = 0;
				value = (value >> 24) | ((value >> 8) & 0xff00) | ((value & 0xff00) << 8) | (value << 24);
				*(unsigned int*)out = value;
				out += 4;
			}
			{
				unsigned int value = 0;
				value = (value >> 24) | ((value >> 8) & 0xff00) | ((value & 0xff00) << 8) | (value << 24);
				*(unsigned int*)out = value;
				out += 4;
			}
			break;
	}

	return (int)(out - (char*)dst);
}

// FUNCTION: XWA 0x588CFF
void ImVimaResetState(ImVimaState* state) {
	state->stepIndex[1] = 0;
	state->stepIndex[0] = 0;
	state->predictor[1] = 0;
	state->predictor[0] = 0;
}

// FUNCTION: XWA 0x589886
unsigned int ImVimaEncodeBlock(ImVimaState* state, unsigned char* dst, int16_t* samples,
							   unsigned int sampleCount, unsigned int channelCount, int nativeEndian,
							   int continueState) {
	int bitCount;
	unsigned char* out;
	uint16_t bitBuffer;
	unsigned int channel;
	unsigned int i;
	uint16_t* samplePtr;
	int stepIndex;
	int predictor;
	int diff;
	unsigned char code;
	unsigned char sign;
	unsigned char codeMask;
	int step;
	unsigned char stepBits;
	int bitsLeft;
	int mask;
	int delta;
	int adjust;
	unsigned char freeBits;

	bitCount = 0;
	out = dst;
	bitBuffer = 0;

	if (!continueState) {
		state->stepIndex[1] = 0;
		state->stepIndex[0] = 0;
		state->predictor[1] = 0;
		state->predictor[0] = 0;
	}

	for (channel = 0; channel < channelCount; ++channel) {
		samplePtr = (uint16_t*)samples + channel;
		stepIndex = state->stepIndex[channel];
		predictor = state->predictor[channel];

		for (i = 0; i < sampleCount; ++i, samplePtr += channelCount) {
			diff = 0;
			code = 0;
			sign = 0;
			step = g_vimaStepTable[stepIndex];
			if (nativeEndian) {
				delta = *(int16_t*)samplePtr - predictor;
			} else {
				delta = (((*samplePtr & 0xff) << 8) | (*samplePtr >> 8)) - predictor;
			}
			stepBits = g_vimaCodeBits[stepIndex];
			bitsLeft = stepBits - 1;
			mask = 1 << bitsLeft;
			codeMask = (unsigned char)(mask - 1);

			if (delta < 0) {
				sign = (unsigned char)mask;
				delta = -delta;
			}

			for (;;) {
				mask >>= 1;
				if (!bitsLeft--) {
					break;
				}
				if (delta >= step) {
					code = (unsigned char)(code | mask);
					delta -= step;
					diff += step;
				}
				step >>= 1;
			}

			if (code) {
				diff += step;
			}

			freeBits = (unsigned char)(8 - (bitCount & 7));
			bitBuffer = (uint16_t)((bitBuffer << stepBits) | sign | code);
			bitCount += stepBits;
			if (stepBits >= freeBits) {
				*out++ = (unsigned char)(bitBuffer >> (stepBits - freeBits));
			}

			if ((unsigned char)code == codeMask) {
				predictor =
					nativeEndian ? *(int16_t*)samplePtr : (((*samplePtr & 0xff) << 8) | (*samplePtr >> 8));
				bitBuffer = (uint16_t)((bitBuffer << 8) | (((unsigned int)predictor >> 8) & 0xff));
				*out++ = (unsigned char)(bitBuffer >> (bitCount & 7));
				bitBuffer = (uint16_t)((bitBuffer << 8) | (predictor & 0xff));
				*out++ = (unsigned char)(bitBuffer >> (bitCount & 7));
			} else {
				adjust = sign ? -diff : diff;
				predictor += adjust;
				if (predictor < -32768) {
					predictor = -32768;
				} else if (predictor > 32767) {
					predictor = 32767;
				}
			}

			stepIndex += g_vimaStepAdjust[stepBits][code];
			if (stepIndex < 0) {
				stepIndex = 0;
			}
			if (stepIndex > 88) {
				stepIndex = 88;
			}
		}

		state->stepIndex[channel] = (char)stepIndex;
		state->predictor[channel] = (int16_t)predictor;
	}

	if ((bitCount & 7) != 0) {
		bitBuffer = (uint16_t)(bitBuffer << (8 - (bitCount & 7)));
		*out++ = (unsigned char)(bitBuffer & 0xff);
	}
	return (unsigned int)(out - dst);
}

// FUNCTION: XWA 0x589F93
int ImVimaEncodeStats(unsigned char* dst, int16_t* samples, int byteCount, FILE* statsFile) {
	int leftHist[17];
	int rightHist[17];
	unsigned char* out;
	int16_t* src;
	int i;
	int bits;
	int value;
	int leftShift;
	int rightShift;
	int leftSaved;
	int rightSaved;
	int useLeft;
	int leftRound;
	int rightRound;
	int left;
	int right;
	int leftDecoded;
	int rightDecoded;

	out = dst;
	byteCount >>= 1;
	for (i = 0; i < 17; ++i) {
		rightHist[i] = 0;
		leftHist[i] = 0;
	}

	for (i = 0, src = samples; i < byteCount; i += 2) {
		value = *src++;
		value = value < 0 ? -value : value;
		for (bits = 1; value; value >>= 1, ++bits) {
		}
		++leftHist[bits];

		value = *src++;
		value = value < 0 ? -value : value;
		for (bits = 1; value; value >>= 1, ++bits) {
		}
		++rightHist[bits];
	}

	leftShift = rightShift = 8;
	while (leftShift > 0 && !leftHist[leftShift + 8]) {
		--leftShift;
	}
	while (rightShift > 0 && !rightHist[rightShift + 8]) {
		--rightShift;
	}

	/* value counts the free escape slots here */
	value = 192;
	leftSaved = rightSaved = 0;
	while (value) {
		if (leftShift > 0 && rightShift > 0) {
			if (leftHist[leftShift + 8] < rightHist[rightShift + 8]) {
				useLeft = 1;
			} else {
				useLeft = 0;
			}
		} else if (leftShift > 0) {
			useLeft = 1;
		} else if (rightShift > 0) {
			useLeft = 0;
		} else {
			break;
		}

		if (useLeft) {
			if (leftHist[leftShift + 8] > value) {
				break;
			}
			value -= leftHist[leftShift + 8];
			--leftShift;
			++leftSaved;
		} else {
			if (rightHist[rightShift + 8] > value) {
				break;
			}
			value -= rightHist[rightShift + 8];
			--rightShift;
			++rightSaved;
		}
	}

	leftRound = leftShift ? 1 << (leftShift - 1) : 0;
	rightRound = rightShift ? 1 << (rightShift - 1) : 0;

	if (statsFile) {
		fprintf(statsFile, "L = %4d:", leftShift);
		for (i = 0; i < 16; ++i) {
			fprintf(statsFile, "%4d,", leftHist[i]);
		}
		fprintf(statsFile, "%4d\n", leftHist[16]);
		fprintf(statsFile, "R = %4d:", rightShift);
		for (i = 0; i < 16; ++i) {
			fprintf(statsFile, "%4d,", rightHist[i]);
		}
		fprintf(statsFile, "%4d\n", rightHist[16]);
		fprintf(statsFile, "%d escape slots used, %dL/%dR bits saved\n\n", 192 - value, leftSaved,
				rightSaved);
	}

	/* two bytes for the size, which is filled in at the end */
	*out = 0;
	*out++ = 0;
	++out;
	*out++ = (unsigned char)((leftShift << 4) + rightShift);

	for (i = 0, src = samples; i < byteCount; i += 2) {
		left = *src++;
		value = left;
		value = value < 0 ? value - leftRound : value + leftRound;
		value = value < -32767 ? -32767 : value;
		value = value > 32767 ? 32767 : value;
		value >>= leftShift;
		leftDecoded = value << leftShift;
		if (value > 127 || value < -127) {
			*out++ = 0x80;
			*out++ = (unsigned char)(leftDecoded >> 8);
			*out++ = (unsigned char)leftDecoded;
		} else {
			*out++ = (unsigned char)value;
		}

		right = *src++;
		value = right;
		value = value < 0 ? value - rightRound : value + rightRound;
		value = value < -32767 ? -32767 : value;
		value = value > 32767 ? 32767 : value;
		value >>= rightShift;
		rightDecoded = value << rightShift;
		if (value > 127 || value < -127) {
			*out++ = 0x80;
			*out++ = (unsigned char)(rightDecoded >> 8);
			*out++ = (unsigned char)rightDecoded;
		} else {
			*out++ = (unsigned char)value;
		}
	}

	value = (int)(out - dst);
	out = dst;
	*out++ = (unsigned char)((value - 2) >> 8);
	*out++ = (unsigned char)(value - 2);
	return value;
}

// FUNCTION: XWA 0x588771
unsigned int ImVimaEncode(ImVimaState* state, unsigned char* dst, int16_t* samples, unsigned int byteCount,
						  unsigned int channelCount) {
	unsigned char* start;
	unsigned int chunkSize;

	if (channelCount > 2) {
		channelCount -= 2;
		*dst++ = (unsigned char)(channelCount > 1 ? ~state->stepIndex[0] : state->stepIndex[0]);
		*(uint16_t*)dst =
			(uint16_t)((((uint16_t)state->predictor[0] & 0xFF) << 8) | ((uint16_t)state->predictor[0] >> 8));
		dst += 2;
		if (channelCount > 1) {
			*dst++ = (unsigned char)state->stepIndex[1];
			*(uint16_t*)dst = (uint16_t)((((uint16_t)state->predictor[1] & 0xFF) << 8) |
										 ((uint16_t)state->predictor[1] >> 8));
			dst += 2;
		}
		return channelCount * 3 +
			   ImVimaEncodeBlock(state, dst, samples, byteCount / (channelCount * 2), channelCount, 1, 1);
	} else {
		start = dst;
		*dst++ = 0xE4;
		*dst++ = 0x11;
		*dst++ = 0x11;
		*dst++ = 0x64;
		*dst++ = 0x22;
		*dst++ = 0x22;
		*dst++ = 'W';
		*dst++ = 'V';
		*dst++ = 'S';
		*dst++ = 'M';
		while (byteCount) {
			chunkSize = 4096;
			if (byteCount > 4096) {
				byteCount -= 4096;
			} else {
				chunkSize = byteCount;
				byteCount = 0;
			}
			dst += ImVimaEncodeStats(dst, samples, chunkSize, NULL);
			samples += 2048;
		}
		return (unsigned int)(dst + 10 - start);
	}
}

// FUNCTION: XWA 0x58A622
unsigned int ImDecodeWvsm(int16_t* dst, unsigned char* src, int byteCount) {
	int sampleCount;
	unsigned char* srcCur;
	int header;
	int leftShift;
	int rightShift;
	int i;
	int left;
	int right;
	int16_t* dstCur;

	srcCur = src;
	dstCur = dst;
	byteCount &= 0xfffffffe;
	sampleCount = byteCount >> 1;
	left = *srcCur;
	++srcCur;
	left <<= 8;
	left |= *srcCur;
	++srcCur;
	header = *srcCur;
	++srcCur;
	leftShift = header >> 4;
	rightShift = header & 0xf;

	for (i = 0; i < sampleCount; i += 2) {
		left = *srcCur;
		++srcCur;
		if (left == 0x80) {
			left = *srcCur << 8;
			++srcCur;
			*dstCur = (int16_t)(left + *srcCur);
			++dstCur;
			++srcCur;
		} else {
			*dstCur = (int16_t)((signed char)left << leftShift);
			++dstCur;
		}

		right = *srcCur;
		++srcCur;
		if (right == 0x80) {
			right = *srcCur << 8;
			++srcCur;
			*dstCur = (int16_t)(right + *srcCur);
			++dstCur;
			++srcCur;
		} else {
			*dstCur = (int16_t)((signed char)right << rightShift);
			++dstCur;
		}
	}

	return (unsigned int)(srcCur - src);
}

// FUNCTION: XWA 0x589C7C
void ImVimaDecodeAdpcm(ImVimaState* state, int16_t* dst, unsigned char* src, int sampleCount,
					   unsigned int channelCount, int resetFlag) {
	unsigned short step;
	unsigned char* srcCur;
	unsigned int code;
	unsigned int channel;
	unsigned int i;
	unsigned int j;
	int sample;
	int bitCount;
	int value;
	unsigned short bitBuffer;
	int stepIndex;

	srcCur = src;
	bitCount = 0;
	if (!g_vimaTableInit) {
		for (i = 0; i < 64; ++i) {
			for (j = 0; j < 89; ++j) {
				step = g_vimaStepTable[j];
				code = 32;
				channel = 0;
				while (code) {
					if ((code & i) != 0) {
						channel += step;
					}
					code >>= 1;
					step >>= 1;
				}
				g_vimaDecodeTable[j][i] = (unsigned short)channel;
			}
		}
		g_vimaTableInit = 1;
	}

	if (!resetFlag) {
		state->stepIndex[1] = 0;
		state->stepIndex[0] = 0;
		state->predictor[1] = 0;
		state->predictor[0] = 0;
	}

	bitBuffer = *srcCur++;
	bitBuffer <<= 8;
	bitBuffer |= *srcCur++;
	for (channel = 0; channel < channelCount; ++channel) {
		int samplesLeft;
		int16_t* dstCur;

		samplesLeft = sampleCount;
		stepIndex = state->stepIndex[channel];
		sample = state->predictor[channel];
		dstCur = dst + channel;
		channelCount <<= 1;

		while (samplesLeft--) {
			unsigned char stepBits;
			int maskBit;
			unsigned char codeMask;

			stepBits = g_vimaCodeBits[stepIndex];
			maskBit = 1 << (stepBits - 1);
			codeMask = (unsigned char)(maskBit - 1);
			bitCount += stepBits;
			code = ((unsigned int)bitBuffer >> (16 - bitCount)) & (maskBit | codeMask);
			if (bitCount > 7) {
				bitCount -= 8;
#ifndef XWA_MODERN
				bitBuffer <<= 8;
				*(unsigned char*)&bitBuffer = *srcCur++;
#else
				bitBuffer = (unsigned short)((bitBuffer << 8) | *srcCur);
				++srcCur;
#endif
			}

			if ((code & maskBit) != 0) {
				code ^= maskBit;
			} else {
				maskBit = 0;
			}

			if (code == codeMask) {
				sample = (int16_t)(bitBuffer << bitCount);
#ifndef XWA_MODERN
				bitBuffer <<= 8;
				*(unsigned char*)&bitBuffer = *srcCur++;
#else
				bitBuffer = (unsigned short)((bitBuffer << 8) | *srcCur++);
#endif
#ifndef XWA_MODERN
				*(unsigned char*)&sample = (unsigned char)(bitBuffer >> (8 - bitCount));
#else
				sample = (sample & ~0xff) | ((bitBuffer >> (8 - bitCount)) & 0xff);
#endif
#ifndef XWA_MODERN
				bitBuffer <<= 8;
				*(unsigned char*)&bitBuffer = *srcCur++;
#else
				bitBuffer = (unsigned short)((bitBuffer << 8) | *srcCur++);
#endif
			} else {
				value = g_vimaDecodeTable[stepIndex][code << (7 - stepBits)];
				if ((unsigned short)code) {
					value += (short)g_vimaStepTable[stepIndex] >> (stepBits - 1);
				}
				if ((unsigned short)maskBit) {
					sample -= value;
					if (sample <= -32768) {
						sample = -32768;
					}
				} else {
					sample += value;
					if (sample >= 32767) {
						sample = 32767;
					}
				}
			}

			*dstCur = (int16_t)sample;
			dstCur = (int16_t*)((char*)dstCur + channelCount);
			{
				int nextStepIndex;

				nextStepIndex = stepIndex + g_vimaStepAdjust[stepBits][code];
				if (nextStepIndex <= 0) {
					nextStepIndex = 0;
				} else if (nextStepIndex >= 88) {
					nextStepIndex = 88;
				}
				stepIndex = nextStepIndex;
			}
		}

		channelCount >>= 1;
		state->stepIndex[channel] = (char)stepIndex;
		state->predictor[channel] = (int16_t)sample;
	}
}

// FUNCTION: XWA 0x588D23
void ImVimaDecodeBlock(ImVimaState* state, int16_t* dst, char* src, unsigned int sampleCount) {
	unsigned int channels;

	channels = 1;
	state->stepIndex[0] = *src;
	++src;
	if (state->stepIndex[0] < 0) {
		state->stepIndex[0] = (char)~state->stepIndex[0];
		++channels;
	}

	state->predictor[0] =
		(int16_t)((((unsigned int)*(unsigned short*)src & 0xffu) << 8) | (*(unsigned short*)src >> 8));
	src += 2;
	if (channels > 1) {
		state->stepIndex[1] = *src;
		++src;
		state->predictor[1] =
			(int16_t)((((unsigned int)*(unsigned short*)src & 0xffu) << 8) | (*(unsigned short*)src >> 8));
		src += 2;
	}

	if (channels == 2 && state->predictor[0] == 0x1111 && state->stepIndex[1] == 100 &&
		state->predictor[1] == 0x2222 && memcmp(src, "WVSM", 4u) == 0) {
		src += 4;
		while (sampleCount) {
			unsigned int chunkBytes;

			chunkBytes = 4096;
			if (sampleCount > 4096) {
				sampleCount -= 4096;
			} else {
				chunkBytes = sampleCount;
				sampleCount = 0;
			}
			src += ImDecodeWvsm(dst, (unsigned char*)src, (int)chunkBytes);
			dst += 2048;
		}
		return;
	}

	ImVimaDecodeAdpcm(state, dst, (unsigned char*)src, (int)(sampleCount / (2 * channels)), channels, 1);
}
