// Video adapter, from a VM's configuration: CGA or MDA.
#ifndef YAX86_SHARED_UI_VM_VIDEO_ADAPTER_SCREEN_H
#define YAX86_SHARED_UI_VM_VIDEO_ADAPTER_SCREEN_H

#include "core/video.h"
#include "shared/ui/screen.h"

#ifdef __cplusplus
extern "C" {
#endif  // __cplusplus

typedef struct VMVideoAdapterScreenConfig {
  // Initial selection, and where the chosen adapter is written on selection.
  // Must outlive the screen.
  YVideoAdapter* chosen;
  // Status-row key legend, or NULL for kListBoxHint. Must outlive the screen
  // if non-NULL.
  const char* hint;
} VMVideoAdapterScreenConfig;

// Show the video adapters, with *config->chosen selected. Choosing one writes
// it to *config->chosen before the screen goes back. config may live on the
// stack; its pointed-to objects must outlive the screen.
ScreenResult VMVideoAdapterScreenOpen(const VMVideoAdapterScreenConfig* config);

#ifdef __cplusplus
}
#endif  // __cplusplus

#endif  // YAX86_SHARED_UI_VM_VIDEO_ADAPTER_SCREEN_H
