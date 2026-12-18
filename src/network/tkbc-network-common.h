#ifndef TKBC_NETWORK_COMMON_H
#define TKBC_NETWORK_COMMON_H

#include "../../external/space/space.h"
#include "messages/tkbc-binary-protocol.h"
#include "tkbc-servers-common.h"

#include "raylib.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

void tkbc_reset_space_and_null_message(Space *space, Message *message);

void tkbc_assign_values_to_kitestate(Kite_State *state, float x, float y, float angle, Color color, UUID texture_id,
                                     bool is_reversed, bool is_active, bool is_script_kite);
void tkbc_assign_values_to_kitestate_from_source(Kite_State *state, float x, float y, float angle, Color color,
                                                 UUID texture_id, bool is_reversed, bool is_active, bool is_script_kite,
                                                 ssize_t source_kite_id, size_t controller_count,
                                                  UUID owner_script_id);

int tkbc_parse_single_kite_value(Message *reader, ssize_t kite_id, size_t *parsed_id, ssize_t *source_kite_id,
                                 size_t *controller_count);

bool tkbc_message_script(Client *client, bool overwrite_was_send);
bool tkbc_message_append_script(Space *space, Message *message, UUID script_id);

bool tkbc_parse_image(Message *reader, Space *data_space, unsigned char **data, int *data_size, int *width, int *height,
                      int *format, UUID *texture_id, bool *is_dual_line);
bool tkbc_parse_message_kite_value(Message *reader, size_t *kite_id, float *x, float *y, float *angle, Color *color,
                                   UUID *texture_id, int *texture_width, int *texture_height, int *texture_format,
                                   Space *data_space, unsigned char **texture_data, int *texture_data_size,
                                   UUID *inline_texture_id, bool *is_reversed, bool *is_active, bool *is_script_kite,
                                   bool *is_dual_line, UUID *owner_script_id);
void tkbc_message_append_script_toggle(Message *message_buffer, Space *space);
void tkbc_message_append_script_toggle_for(Message *message_buffer, Space *space, UUID script_id);
void tkbc_message_append_script_next(Message *message_buffer, Space *space, uint8_t action, UUID script_id);
void tkbc_message_write_kite_array_order(Message *message, Space *space, const Kite_States *kite_array);
bool tkbc_message_read_and_apply_kite_array_order(Message *reader, Kite_States *kite_array);

#endif  // TKBC_NETWORK_COMMON_H
