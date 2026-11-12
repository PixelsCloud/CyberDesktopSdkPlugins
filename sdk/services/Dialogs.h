#ifndef CYBERDESKTOP_DIALOGS_SERVICE_H
#define CYBERDESKTOP_DIALOGS_SERVICE_H

#include "sdk/PluginApi.h"

#define CD_SERVICE_DIALOGS "ui.dialogs"
#define CD_DIALOG_CONFIRM 1u
#define CD_DIALOG_TEXT 2u
#define CD_DIALOG_DANGEROUS 1u

#pragma pack(push, 8)
#ifdef __cplusplus
extern "C" {
#endif

typedef struct CdDialogRequest {
    uint32_t struct_size, kind, flags, maximum_utf8_bytes;
    const char* title;
    const char* message;
    const char* text;
    const char* placeholder;
    const char* accept_text;
    const char* cancel_text;
    const char* language;
} CdDialogRequest;

typedef void(CD_CALL* CdDialogCallback)(void* user, uint64_t request, uint32_t accepted, const char* utf8,
                                        uint32_t length);

/* Optional UI-thread service, v1. One asynchronous dialog per instance. Strings
   are copied by open (each <=4096 bytes), callback text is borrowed for that call.
   TEXT trims surrounding whitespace and requires one nonempty line; the byte
   limit is 1..2048. Confirmation text is plain text, never markup. Opening never
   invokes the callback inline. Cancel, pause and host destruction synchronously
   revoke callbacks and close the dialog, including queued completion delivery.
   No nested event loop and no allocation ownership crosses the C ABI. */
typedef struct CdDialogsApi {
    uint32_t struct_size, version;
    CdResult(CD_CALL* open)(void* context, const CdDialogRequest* request, CdDialogCallback callback, void* user,
                            uint64_t* id);
    CdResult(CD_CALL* cancel)(void* context, uint64_t id);
} CdDialogsApi;

#ifdef __cplusplus
}
#endif
#pragma pack(pop)
#endif
