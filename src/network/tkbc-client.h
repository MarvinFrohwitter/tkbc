#ifndef TKBC_CLIENT_H
#define TKBC_CLIENT_H

#include "../global/tkbc-popup.h"
#include "tkbc-network-common.h"
#include <stdbool.h>
#include <stdint.h>

void tkbc_client_usage(const char *program_name);
bool tkbc_client_commandline_check(int argc, const char *program_name);
int tkbc_client_socket_creation(const char *host, const char *port);

void tkbc_register_kite_from_values(size_t kite_id, float x, float y, float angle, Color color, UUID texture_id,
                                    bool is_reversed, bool is_active, bool is_script_kite, UUID owner_script_id);
void sending_script_handler(void);
bool send_message_handler(void);
bool received_message_handler(Message *message);
bool message_queue_handler(bool *eof);
void tkbc_client_input_handler_kite(void);
void tkbc_client_send_kite_selection(size_t kite_id, bool selected);
void tkbc_client_send_pending_script_deletes(void);
void tkbc_client_send_pending_script_updates(void);
void tkbc_client_send_selected_script(void);
void tkbc_client_file_handler(void);
void tkbc_client_input_handler_script(void);

bool tkbc_run(Env *env);
void tkbc_init_online_or_offline_state(Env *env, const char *host, const char *port);
void tkbc_connection_input(Env *env, Popup *popup, const char *host_default, const char *port_default);
const char *tkbc_connection_host(void);
const char *tkbc_connection_port(void);

#endif  // TKBC_CLIENT_H
