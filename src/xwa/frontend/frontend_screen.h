#ifndef XWA_FRONTEND_FRONTEND_SCREEN_H
#define XWA_FRONTEND_FRONTEND_SCREEN_H

#include "xwa/frontend/frontend_image.h"
#include "xwa/frontend/frontend_rect.h"

#ifdef __cplusplus
extern "C" {
#endif

enum {
	FRONTEND_SCREEN_MAX_STACK = 10,
};

typedef int (*FrontendScreenUpdateFn)(int frameCounter);
typedef int (*FrontendScreenExitFn)(int frameCounter);

typedef struct FrontendScreenState {
	ImageResource savedImage;
	FrontendRect savedRect;
	FrontendRect savedClipRect;
	FrontendScreenUpdateFn updateFn;
	FrontendScreenExitFn exitFn;
	int savedFrameCounter;
} FrontendScreenState;

void FrontendScreen_SetCallbacks(FrontendScreenUpdateFn updateFn, FrontendScreenExitFn exitFn);
int FrontendScreen_QueuePush(FrontendScreenUpdateFn updateFn, FrontendRect* screenRect);
#ifndef XWA_MODERN
/* The port's modal screens are in xwa_runtime/frontend/modal_screen.h. */
int FrontendScreen_RunModal(FrontendScreenUpdateFn updateFn, FrontendRect* screenRect);
#endif
int FrontendScreen_PushState(FrontendScreenUpdateFn updateFn, FrontendRect* screenRect);
void FrontendScreen_PopState(void);

#ifdef __cplusplus
}
#endif

#endif
