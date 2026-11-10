#ifndef ASTREA_EXPLORER_CLIPBOARD_CORE_H
#define ASTREA_EXPLORER_CLIPBOARD_CORE_H
#include "explorer_core.h"
#ifdef __cplusplus
extern "C" {
#endif

typedef bool (*ExplorerClipboardNameExists)(void *context, ExplorerCoreString name);

/* Output buffers are owned and freed with explorer_core_bytes_free. The
 * existence probe borrows an ASCII filename for the duration of the call. */
ExplorerCoreBytes explorer_clipboard_uri_list(ExplorerCoreStringList encoded_urls);
ExplorerCoreBytes explorer_clipboard_image_name(ExplorerClipboardNameExists exists, void *context);
typedef bool (*ExplorerClipboardEncodeImage)(void *context, ExplorerCoreString *encoded);
/* Return 0 on success, 1 for a directory error, 2 for a filename error, and 3
 * for an encoding or write error. The returned filename must be freed. */
int32_t explorer_clipboard_save_image(ExplorerCoreString directory, ExplorerClipboardEncodeImage encode,
                                     void *context, ExplorerCoreBytes *filename);
typedef bool (*ExplorerClipboardDecodeImage)(void *context, size_t format_index);
/* Try image MIME formats in order until the synchronous Qt decode succeeds. */
bool explorer_clipboard_decode_image(ExplorerCoreStringList formats,
                                     ExplorerClipboardDecodeImage decode, void *context);
#ifdef __cplusplus
}
#endif
#endif
