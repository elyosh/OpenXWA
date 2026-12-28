// FLAGS: XWA /O2 /G6

#include "xwa/assets/file_io.h"

#include "xwa/audio/cd_audio.h"
#include "xwa/frontend/frontend_state.h"
#ifndef XWA_MODERN
#include "xwa_runtime/compat/win32_api.h"

#include <ctype.h>
#include <direct.h>
#include <stdlib.h>
#include <string.h>

/* file_io.h defines a macro that drops the root folder of the port. */
#undef File_Open
#endif

// GLOBAL: XWA 0x7829C8
int16_t g_openFileCount;
// GLOBAL: XWA 0x80DA60
char FileName[256] = { 0 };
// GLOBAL: XWA 0x910780
XwaFile* g_stream = NULL;
// GLOBAL: XWA 0x7B7000
int16_t g_fileReadAbortFlag = 0;

#ifndef XWA_MODERN
// FUNCTION: XWA 0x52AD30
XwaFile* File_Open(const char* fileName, const char* mode) {
	XwaFile* stream;
	char path[256];

	stream = fopen(fileName, mode);
	if (stream != NULL) {
		++g_openFileCount;
		return stream;
	}

	/* Try the CD. */
	if (mode[0] != 'w' && mode[0] != 'a' && g_frontState.cdDriveLetter) {
		CDAudio_SuspendPlayback();
		sprintf(path, "%c:\\%s", g_frontState.cdDriveLetter, fileName);
		stream = fopen(path, mode);
		if (stream != NULL) {
			++g_openFileCount;
		}
		CDAudio_RequestResumePlayback();
	}

	return stream;
}
#endif

// FUNCTION: XWA 0x52ADD0
int File_Close(XwaFile* stream) {
	if (stream != NULL) {
		--g_openFileCount;
#ifdef XWA_MODERN
		return AeronVfs_Close(stream) ? 0 : -1;
#else
		return fclose(stream);
#endif
	}

	return 0;
}

// FUNCTION: XWA 0x52ADF0
int File_Seek(XwaFile* stream, int offset, int16_t origin) {
#ifdef XWA_MODERN
	return AeronVfs_Seek(stream, offset, origin) ? 0 : -1;
#else
	return fseek(stream, offset, origin);
#endif
}

// FUNCTION: XWA 0x52AE10
int File_Tell(XwaFile* stream) {
#ifdef XWA_MODERN
	return (int)AeronVfs_Tell(stream);
#else
	return ftell(stream);
#endif
}

// FUNCTION: XWA 0x52AE20
int File_GetSize(XwaFile* stream) {
	int position;
	int size;

	position = File_Tell(stream);
	File_Seek(stream, 0, SEEK_END);
	size = File_Tell(stream);
	File_Seek(stream, position, SEEK_SET);
	return size;
}

#ifndef XWA_MODERN
// FUNCTION: XWA 0x50E5A0
void File_PrintFatalMessageAndExit(char* message, int exitCode) {
	fprintf(stderr, message);
	exit(exitCode);
}
#endif

// FUNCTION: XWA 0x52AEF0
extern __inline int16_t File_ReadCount(XwaFile* stream, void* buffer, size_t count) {
#ifdef XWA_MODERN
	return AeronVfs_Read(stream, buffer, count, NULL) != 0;
#else
	int16_t failed;

	failed = fread(buffer, 1, count, stream) != count;
	return failed == 0;
#endif
}

// FUNCTION: XWA 0x52AE60
int16_t File_ReadByte(XwaFile* stream, void* buffer) { return File_ReadCount(stream, buffer, 1); }

// FUNCTION: XWA 0x52AE90
int16_t File_ReadWord(XwaFile* stream, void* buffer) { return File_ReadCount(stream, buffer, 2); }

// FUNCTION: XWA 0x52AEC0
int16_t File_ReadDword(XwaFile* stream, void* buffer) { return File_ReadCount(stream, buffer, 4); }

// FUNCTION: XWA 0x52AFB0
extern __inline int16_t File_WriteCount(XwaFile* stream, const void* buffer, size_t count) {
#ifdef XWA_MODERN
	return AeronVfs_Write(stream, buffer, count, NULL) != 0;
#else
	int16_t failed;

	failed = fwrite(buffer, 1, count, stream) != count;
	return failed == 0;
#endif
}

// FUNCTION: XWA 0x52AF20
int16_t File_WriteByte(XwaFile* stream, unsigned char value) { return File_WriteCount(stream, &value, 1); }

// FUNCTION: XWA 0x52AF50
int16_t File_WriteWord(XwaFile* stream, int16_t value) { return File_WriteCount(stream, &value, 2); }

// FUNCTION: XWA 0x52AF80
int16_t File_WriteDword(XwaFile* stream, int value) { return File_WriteCount(stream, &value, 4); }

// FUNCTION: XWA 0x52AFE0
int File_CheckGameCdPresent(int diskNum) {
#ifdef XWA_MODERN
	/* The port doesn't need the CD. */
	(void)diskNum;
	return 1;
#else
	FILE* stream;
	char path[80];

	if (!g_frontState.cdDriveLetter) {
		return 0;
	}

	if (diskNum) {
		strcpy(path, "c:\\disk2.id");
		path[0] = g_frontState.cdDriveLetter;
		stream = fopen(path, "rb");
		if (stream == NULL) {
			return 0;
		}
	} else {
		strcpy(path, "c:\\alliance\\disk1.id");
		path[0] = g_frontState.cdDriveLetter;
		stream = fopen(path, "rb");
		if (stream == NULL) {
			strcpy(path, "c:\\disk1.id");
			path[0] = g_frontState.cdDriveLetter;
			stream = fopen(path, "rb");
			if (stream == NULL) {
				return 0;
			}
		}
	}
	fclose(stream);

	strcpy(path, "b:\\wave\\rebel_pilot1\\A0P1001.wav");
	path[0] = g_frontState.cdDriveLetter;
	stream = fopen(path, "rb");
	if (stream == NULL) {
		return 0;
	}
	fclose(stream);
	return 1;
#endif
}

// FUNCTION: XWA 0x52B100
char File_GetCdDriveLetter(void) { return g_frontState.cdDriveLetter; }

// FUNCTION: XWA 0x52B110
char File_GetInstallDriveLetter(void) { return g_frontState.installDriveLetter; }

#ifndef XWA_MODERN
/* Returns the letter of the first CD drive that has the file, or 0. */
// FUNCTION: XWA 0x52B120
char File_FindCdDriveLetter(const char* relativeCdFilePath) {
	int found;
	int size;
	int i;
	char* drive;
	FILE* stream;
	char path[80];
	char drives[260];

	found = 0;
	size = GetLogicalDriveStringsA(0, NULL);
	GetLogicalDriveStringsA(size, drives);
	/* Each entry has 4 bytes, such as "c:\\" and its terminator. */
	drive = drives;
	for (i = 0; i < size; i += 4) {
		if (GetDriveTypeA(drive) == DRIVE_CDROM) {
			strcpy(path, drive);
			strcat(path, relativeCdFilePath + 1);
			stream = fopen(path, "r");
			if (stream != NULL) {
				fclose(stream);
				found = 1;
				break;
			}
		}
		drive += 4;
	}

	if (found) {
		return *drive;
	}
	return 0;
}
#endif

/* Finds the drive letters of the CD and the install folder, and changes to the
   install folder. */
// FUNCTION: XWA 0x52B220
void File_DetectGameAndCdPaths(const char* requiredCdFilePath) {
#ifdef XWA_MODERN
	/* The port finds the game files with the VFS and doesn't need the CD. */
	(void)requiredCdFilePath;
#else
	void* key;
	unsigned char driveLetter;
	unsigned int size;
	char joystickId[32];

	if (requiredCdFilePath != NULL) {
		g_frontState.cdDriveLetter = File_FindCdDriveLetter(requiredCdFilePath);
	}
	g_frontState.installDriveLetter = (char)(_getdrive() + 'a' - 1);
	_getcwd(g_frontState.installPath, 256);
	_chdir("..");
	_getcwd(g_frontState.startupParentPath, 256);
	_chdir(g_frontState.installPath);

	if (RegOpenKeyExA(HKEY_LOCAL_MACHINE,
					  "SOFTWARE\\LucasArts Entertainment Company LLC\\X-Wing Alliance\\V2.0", 0, KEY_READ,
					  &key) == 0) {
		size = 256;
		if (RegQueryValueExA(key, "Install Path", NULL, NULL, g_frontState.installPath, &size) == 0) {
			driveLetter = g_frontState.installPath[0];
			if (g_frontState.installPath[strlen(g_frontState.installPath) - 1] == '\\') {
				g_frontState.installPath[strlen(g_frontState.installPath) - 1] = '\0';
			}
			g_frontState.installDriveLetter = (char)tolower(driveLetter);

			memset(joystickId, 0, sizeof(joystickId));
			size = 32;
			RegQueryValueExA(key, "JoystickID", NULL, NULL, joystickId, &size);
			if (joystickId[0]) {
				g_frontState.joystickPreferredId = (unsigned char)atoi(joystickId);
			} else {
				g_frontState.joystickPreferredId = 0;
			}
			RegCloseKey(key);
			_chdir(g_frontState.installPath);
		}
	}
#endif
}
