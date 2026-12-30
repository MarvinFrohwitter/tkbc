#ifndef TKBC_POLL_SERVER_H
#define TKBC_POLL_SERVER_H
#include "tkbc-servers-common.h"
#include <stddef.h>

typedef struct {
    struct pollfd *elements;
    size_t count;
    size_t capacity;
} FDs;

struct pollfd *tkbc_get_pollfd_by_fd(int fd);
Client *tkbc_get_client_by_fd(int fd);
void tkbc_write_to_send_msg_buffer(Client *client, Message message);
void tkbc_write_to_all_send_msg_buffers(Message message);
void tkbc_write_to_all_send_msg_buffers_except(Message message, int fd);

bool tkbc_server_client_has_kite_selection(const Client *client, size_t kite_id);
bool tkbc_server_client_add_kite_selection(Client *client, size_t kite_id);
bool tkbc_server_client_remove_kite_selection(Client *client, size_t kite_id);
size_t tkbc_server_kite_controller_count(size_t kite_id);
void tkbc_server_broadcast_kite_selection(size_t kite_id, int64_t source_kite_id, bool selected,
                                          size_t controller_count, int except_fd);
void tkbc_server_clear_client_kite_selections(int fd, bool broadcast, int except_fd);
void tkbc_server_clear_all_kite_selections(bool broadcast, int except_fd);
void tkbc_server_clear_kite_selections_for_script(UUID script_id);
void tkbc_server_clear_missing_kite_selections(bool broadcast, int except_fd);
void tkbc_server_broadcast_kite_array_order(void);
void tkbc_server_send_kite_array_order_to_client(Client *client);

Kite_State *tkbc_check_for_orphan_kite_states(bool *orphan);
bool tkbc_remove_fd_unorderd(int fd);
bool tkbc_remove_client_by_fd(int fd);
int tkbc_remove_connection(Client client, bool retry);
void tkbc_remove_connection_retry(Client client);
void tkbc_server_shutdown_client(Client client, bool force);
void tkbc_message_hello_write_to_send_msg_buffer(Client *client);
void tkbc_message_kite_designs_write_to_send_msg_buffer(Client *client);
bool tkbc_message_kiteadd_write_to_all_send_msg_buffers(size_t client_index);
void tkbc_message_clientkites_write_to_send_msg_buffer(Client *client, bool overwrite_is_active);
void tkbc_client_prolog(Client *client);
bool tkbc_server_accept(int listening_socket);
bool tkbc_sockets_read(Client *client);
int tkbc_socket_write(Client *client);
bool tkbc_server_handle_client(Client *client);
void tkbc_socket_handling(void);
int tkbc_poll(int timeout);
bool tkbc_close(int __fd);

bool tkbc_base_execution(void);

void tkbc_message_clientkites(Message *t_message, Space *tspace, bool overwrite_is_active);
void tkbc_message_clientkites_write_to_all_send_msg_buffers(bool overwrite_is_active);
void tkbc_write_special_clientkites_to_all_send_msg_buffers(Message message);
void tkbc_message_script_meta_data(Message *message, UUID script_id, size_t script_count, size_t frames_index,
                                   bool script_finished, float script_elapsed, float script_duration,
                                   bool times_valid, bool executing);
void tkbc_message_script_meta_data_write_to_all_send_msg_buffers(UUID script_id, size_t script_count,
                                                                 size_t frames_index, bool script_finished);
void tkbc_message_script_meta_data_write_to_send_msg_buffer(Client *client, UUID script_id, size_t script_count,
                                                            size_t frames_index, bool script_finished);
void tkbc_message_script_meta_data_write_to_all_send_msg_buffers_for_execution(Script_Execution *execution);
void tkbc_message_script_meta_data_write_to_send_msg_buffer_for_execution(Client *client,
                                                                           Script_Execution *execution);
void tkbc_message_script_meta_data_write_to_all_send_msg_buffers_for_removed(UUID script_id);
bool tkbc_message_kite_value_write_to_all_send_msg_buffers_except(size_t client_id, size_t source_kite_id, int fd);
void tkbc_message_kites_write_to_all_send_msg_buffers(void);
bool tkbc_received_message_handler(Client *client);
void exit_handler();
#endif  // TKBC_POLL_SERVER_H
