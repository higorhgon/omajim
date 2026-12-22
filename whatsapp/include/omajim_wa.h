#ifndef OMAJIM_WA_H
#define OMAJIM_WA_H

#ifdef __cplusplus
extern "C" {
#endif

typedef struct OmajimWaHandle OmajimWaHandle;

/* Invoked from the Rust runtime thread with a UTF-8 JSON object string.
 * The pointer is only valid for the duration of the callback; copy it
 * before returning. */
typedef void (*OmajimWaEventCallback)(void *userdata, const char *json_utf8);

/* Creates a WhatsApp worker bound to data_dir (persists whatsapp.db there).
 * Call omajim_wa_send_command(handle, "{\"cmd\":\"start\"}") to connect. */
OmajimWaHandle *omajim_wa_create(const char *data_dir,
                                 const char *device_name,
                                 OmajimWaEventCallback callback,
                                 void *userdata);

/* Sends a UTF-8 JSON command object to the worker thread. Thread-safe. */
void omajim_wa_send_command(OmajimWaHandle *handle, const char *json_utf8);

/* Stops the worker, joins its runtime, and frees the handle. */
void omajim_wa_destroy(OmajimWaHandle *handle);

#ifdef __cplusplus
}
#endif

#endif /* OMAJIM_WA_H */
