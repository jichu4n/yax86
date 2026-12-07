// Video adapter, from a VM's configuration: CGA or MDA.
#ifndef YAX86_SHARED_UI_VM_VIDEO_ADAPTER_SCREEN_H
#define YAX86_SHARED_UI_VM_VIDEO_ADAPTER_SCREEN_H

#include "core/video.h"
#include "shared/ui/screen.h"

#ifdef __cplusplus
extern "C" {
#endif  // __cplusplus

// Show the video adapters, with *chosen selected. Choosing one writes it to
// *chosen before the screen goes back. chosen must outlive the screen.
ScreenResult VMVideoAdapterScreenOpen(YVideoAdapter* chosen);

#ifdef __cplusplus
}
#endif  // __cplusplus

#endif  // YAX86_SHARED_UI_VM_VIDEO_ADAPTER_SCREEN_H
