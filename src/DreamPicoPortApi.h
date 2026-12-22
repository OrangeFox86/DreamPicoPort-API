#ifndef DREAM_PICO_PORT_API_H
#define DREAM_PICO_PORT_API_H

//! @file Dream Pico Port API C header.

// MIT License
//
// Copyright (c) 2026 James Smith of OrangeFox86
//
// Permission is hereby granted, free of charge, to any person obtaining a copy
// of this software and associated documentation files (the "Software"), to deal
// in the Software without restriction, including without limitation the rights
// to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
// copies of the Software, and to permit persons to whom the Software is
// furnished to do so, subject to the following conditions:
//
// The above copyright notice and this permission notice shall be included in all
// copies or substantial portions of the Software.
//
// THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
// IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
// FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
// AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
// LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
// OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
// SOFTWARE.

#include <stddef.h>
#include <stdint.h>

#if defined(_WIN32) && defined(WIN32_DREAM_PICO_PORT_EXPORTS)
#define DPP_C_API __declspec(dllexport)
#elif defined(_WIN32) && defined(WIN32_DREAM_PICO_PORT_IMPORTS)
#define DPP_C_API __declspec(dllimport)
#else
#define DPP_C_API
#endif

#ifdef __cplusplus
extern "C" {
#endif

typedef struct dpp_device dpp_device;

typedef enum dpp_status
{
    DPP_OK = 0,
    DPP_INVALID_ARGUMENT,
    DPP_DEVICE_ERROR,
    DPP_OUT_OF_MEMORY,
    DPP_EXCEPTION
} dpp_status;

enum
{
    DPP_CMD_SUCCESS = 0x0a,
    DPP_CMD_ATTENTION = 0x0b,
    DPP_CMD_FAILURE = 0x0f,
    DPP_CMD_INVALID = 0xfe,
    DPP_CMD_SEND_FAILURE = -1,
    DPP_CMD_TIMEOUT = -2,
    DPP_CMD_DISCONNECT = -3
};

enum
{
    DPP_HAT_CENTERED = 0,
    DPP_HAT_UP = 1,
    DPP_HAT_UP_RIGHT = 2,
    DPP_HAT_RIGHT = 3,
    DPP_HAT_DOWN_RIGHT = 4,
    DPP_HAT_DOWN = 5,
    DPP_HAT_DOWN_LEFT = 6,
    DPP_HAT_LEFT = 7,
    DPP_HAT_UP_LEFT = 8
};

enum
{
    DPP_BUTTON_A = 0,
    DPP_BUTTON_B = 1,
    DPP_BUTTON_C = 2,
    DPP_BUTTON_X = 3,
    DPP_BUTTON_Y = 4,
    DPP_BUTTON_Z = 5,
    DPP_BUTTON_DPAD_B_R = 6,
    DPP_BUTTON_DPAD_B_L = 7,
    DPP_BUTTON_DPAD_B_D = 8,
    DPP_BUTTON_DPAD_B_U = 9,
    DPP_BUTTON_D = 10,
    DPP_BUTTON_START = 11,
    DPP_VMU1_A = 12,
    DPP_VMU1_B = 15,
    DPP_VMU1_U = 16,
    DPP_VMU1_D = 17,
    DPP_VMU1_L = 18,
    DPP_VMU1_R = 19,
    DPP_CHANGE_DETECT = 20
};

enum
{
    DPP_GAMEPAD_UNAVAILABLE = 0,
    DPP_GAMEPAD_NOT_CONNECTED = 1,
    DPP_GAMEPAD_CONNECTED = 2
};

typedef struct dpp_controller_state
{
    int8_t x;
    int8_t y;
    int8_t z;
    int8_t rz;
    int8_t rx;
    int8_t ry;
    uint8_t hat;
    uint32_t buttons;
    uint8_t pad;
} dpp_controller_state;

typedef struct dpp_filter
{
    const char *serial; /* NULL or empty matches any serial. */
    uint32_t idx;
    uint16_t id_vendor;
    uint16_t id_product;
    uint16_t min_bcd_device;
    uint16_t max_bcd_device;
} dpp_filter;

/* status reports wrapper errors; cmd is meaningful when status is DPP_OK.
 * Other fields are meaningful when cmd is DPP_CMD_SUCCESS.
 * Packet counts are in bytes for Maple and words for Maple32. */
typedef struct dpp_maple_response
{
    dpp_status status;
    int16_t cmd;
    const uint8_t *packet;
    size_t count;
} dpp_maple_response;

typedef struct dpp_maple32_response
{
    dpp_status status;
    int16_t cmd;
    const uint32_t *packet;
    size_t count;
} dpp_maple32_response;

typedef struct dpp_player_reset_response
{
    dpp_status status;
    int16_t cmd;
    uint8_t num_reset;
} dpp_player_reset_response;

typedef struct dpp_change_player_display_response
{
    dpp_status status;
    int16_t cmd;
} dpp_change_player_display_response;

typedef struct dpp_summary_function
{
    uint32_t code;
    uint32_t definition;
} dpp_summary_function;

typedef struct dpp_summary_peripheral
{
    const dpp_summary_function *functions;
    size_t count;
} dpp_summary_peripheral;

typedef struct dpp_get_dc_summary_response
{
    dpp_status status;
    int16_t cmd;
    const dpp_summary_peripheral *peripherals;
    size_t count;
} dpp_get_dc_summary_response;

typedef struct dpp_get_interface_version_response
{
    dpp_status status;
    int16_t cmd;
    uint8_t major;
    uint8_t minor;
} dpp_get_interface_version_response;

typedef struct dpp_get_controller_state_response
{
    dpp_status status;
    int16_t cmd;
    dpp_controller_state state;
} dpp_get_controller_state_response;

typedef struct dpp_refresh_gamepad_response
{
    dpp_status status;
    int16_t cmd;
} dpp_refresh_gamepad_response;

typedef struct dpp_get_connected_gamepads_response
{
    dpp_status status;
    int16_t cmd;
    uint8_t states[4];
} dpp_get_connected_gamepads_response;

/* Synchronous raw response. payload is borrowed until the next synchronous
 * send on the same thread, even if it fails, or until that thread exits. */
typedef struct dpp_raw_response
{
    dpp_status status;
    int16_t cmd;
    const uint8_t *payload;
    size_t size;
} dpp_raw_response;

/* Results of functions returning a value. The value is meaningful only when
 * status is DPP_OK. */
typedef struct dpp_device_result
{
    dpp_status status;
    dpp_device *device;
} dpp_device_result;

typedef struct dpp_count_result
{
    dpp_status status;
    uint32_t count;
} dpp_count_result;

typedef struct dpp_version_result
{
    dpp_status status;
    uint8_t version[3];
} dpp_version_result;

typedef struct dpp_int_result
{
    dpp_status status;
    int value;
} dpp_int_result;

typedef struct dpp_size_result
{
    dpp_status status;
    size_t value;
} dpp_size_result;

typedef struct dpp_u8_result
{
    dpp_status status;
    uint8_t value;
} dpp_u8_result;

/* Callback response pointers and their arrays are borrowed until the callback
 * returns. On wrapper failure status is nonzero and response is NULL.
 * Callbacks and user_data may be used on a library thread. Do not destroy the
 * device, call connect, or call a synchronous send from a callback. */
typedef void (*dpp_maple_callback)(dpp_status status, const dpp_maple_response *response, void *user_data);
typedef void (*dpp_maple32_callback)(dpp_status status, const dpp_maple32_response *response, void *user_data);
typedef void (*dpp_player_reset_callback)(dpp_status status, const dpp_player_reset_response *response, void *user_data);
typedef void (*dpp_change_player_display_callback)(
    dpp_status status, const dpp_change_player_display_response *response, void *user_data
);
typedef void (*dpp_get_dc_summary_callback)(
    dpp_status status, const dpp_get_dc_summary_response *response, void *user_data
);
typedef void (*dpp_get_interface_version_callback)(
    dpp_status status, const dpp_get_interface_version_response *response, void *user_data
);
typedef void (*dpp_get_controller_state_callback)(
    dpp_status status, const dpp_get_controller_state_response *response, void *user_data
);
typedef void (*dpp_refresh_gamepad_callback)(dpp_status status, const dpp_refresh_gamepad_response *response, void *user_data);
typedef void (*dpp_get_connected_gamepads_callback)(
    dpp_status status, const dpp_get_connected_gamepads_response *response, void *user_data
);
typedef void (*dpp_raw_callback)(int16_t cmd, const uint8_t *payload, size_t size, void *user_data);
typedef void (*dpp_disconnect_callback)(const char *reason, void *user_data);

/* Error text belongs to the calling thread, until its next wrapper call.
 * Callback errors can be inspected with dpp_last_error inside the callback. */
DPP_C_API const char *dpp_last_error(void);
DPP_C_API void dpp_filter_init(dpp_filter *filter);
DPP_C_API dpp_device_result dpp_find(const dpp_filter *filter);
DPP_C_API dpp_device_result dpp_open(intptr_t fd);
DPP_C_API dpp_count_result dpp_get_count(const dpp_filter *filter);
DPP_C_API void dpp_set_max_addr(uint64_t max_addr);
DPP_C_API void dpp_destroy(dpp_device *device);

/* Strings are copied into buffer; required includes the terminating NUL.
 * A NULL buffer with capacity zero queries the required size. */
DPP_C_API dpp_status dpp_get_serial(dpp_device *device, char *buffer, size_t capacity, size_t *required);
DPP_C_API dpp_status dpp_get_device_error(dpp_device *device, char *buffer, size_t capacity, size_t *required);
DPP_C_API dpp_version_result dpp_get_version(dpp_device *device);
DPP_C_API dpp_status dpp_connect(dpp_device *device, dpp_disconnect_callback callback, void *user_data);
DPP_C_API dpp_status dpp_disconnect(dpp_device *device);
DPP_C_API dpp_int_result dpp_is_connected(dpp_device *device);
DPP_C_API dpp_size_result dpp_get_num_waiting(dpp_device *device);
DPP_C_API dpp_int_result dpp_get_interface_number(dpp_device *device);
DPP_C_API dpp_u8_result dpp_get_ep_in(dpp_device *device);
DPP_C_API dpp_u8_result dpp_get_ep_out(dpp_device *device);

/* An accepted async send returns a nonzero ID. On failure no callback is
 * registered. callback may be NULL. timeout_ms is passed through unchanged. */
DPP_C_API dpp_status dpp_send_raw(
    dpp_device *device,
    uint8_t cmd,
    const uint8_t *payload,
    size_t size,
    dpp_raw_callback callback,
    void *user_data,
    uint32_t timeout_ms,
    uint64_t *id
);
/* On wrapper failure, status is nonzero, cmd is DPP_CMD_SEND_FAILURE, and
 * payload is NULL with size zero. Otherwise timeout/disconnect is represented
 * by cmd. Never free the returned payload. */
DPP_C_API dpp_raw_response dpp_send_raw_sync(
    dpp_device *device, uint8_t cmd, const uint8_t *payload, size_t size, uint32_t timeout_ms
);
/* Each command has an asynchronous and a synchronous form. Packet arrays
 * are copied before the call returns; Maple requires at least four bytes and
 * Maple32 at least one word. emu selects the emulator interface.
 * Player reset accepts -1 for all players, otherwise indexes are in [0,3].
 * Synchronous calls return a response struct by value. On wrapper failure,
 * status is nonzero, cmd is DPP_CMD_SEND_FAILURE, and other fields are zero.
 * Otherwise, timeout/disconnect is represented by cmd. Pointers inside the
 * returned struct refer to thread-local storage until the next synchronous
 * command call on the same thread, even if it fails, or until that thread
 * exits. Never free these pointers. Scalar fields remain valid independently. */
DPP_C_API dpp_status dpp_send_maple(
    dpp_device *device, const uint8_t *bytes, size_t count, int emu,
    dpp_maple_callback callback, void *user_data, uint32_t timeout_ms, uint64_t *id
);
DPP_C_API dpp_maple_response dpp_send_maple_sync(
    dpp_device *device, const uint8_t *bytes, size_t count, int emu, uint32_t timeout_ms
);
DPP_C_API dpp_status dpp_send_maple32(
    dpp_device *device, const uint32_t *words, size_t count, int emu,
    dpp_maple32_callback callback, void *user_data, uint32_t timeout_ms, uint64_t *id
);
DPP_C_API dpp_maple32_response dpp_send_maple32_sync(
    dpp_device *device, const uint32_t *words, size_t count, int emu, uint32_t timeout_ms
);
DPP_C_API dpp_status dpp_send_player_reset(
    dpp_device *device, int8_t idx, dpp_player_reset_callback callback, void *user_data, uint32_t timeout_ms, uint64_t *id
);
DPP_C_API dpp_player_reset_response dpp_send_player_reset_sync(
    dpp_device *device, int8_t idx, uint32_t timeout_ms
);
DPP_C_API dpp_status dpp_send_change_player_display(
    dpp_device *device, uint8_t idx, uint8_t to_idx,
    dpp_change_player_display_callback callback, void *user_data, uint32_t timeout_ms, uint64_t *id
);
DPP_C_API dpp_change_player_display_response dpp_send_change_player_display_sync(
    dpp_device *device, uint8_t idx, uint8_t to_idx, uint32_t timeout_ms
);
DPP_C_API dpp_status dpp_send_get_dc_summary(
    dpp_device *device, uint8_t idx, dpp_get_dc_summary_callback callback, void *user_data, uint32_t timeout_ms, uint64_t *id
);
DPP_C_API dpp_get_dc_summary_response dpp_send_get_dc_summary_sync(
    dpp_device *device, uint8_t idx, uint32_t timeout_ms
);
DPP_C_API dpp_status dpp_send_get_interface_version(
    dpp_device *device, dpp_get_interface_version_callback callback, void *user_data, uint32_t timeout_ms, uint64_t *id
);
DPP_C_API dpp_get_interface_version_response dpp_send_get_interface_version_sync(
    dpp_device *device, uint32_t timeout_ms
);
DPP_C_API dpp_status dpp_send_get_controller_state(
    dpp_device *device, uint8_t idx, dpp_get_controller_state_callback callback, void *user_data, uint32_t timeout_ms, uint64_t *id
);
DPP_C_API dpp_get_controller_state_response dpp_send_get_controller_state_sync(
    dpp_device *device, uint8_t idx, uint32_t timeout_ms
);
DPP_C_API dpp_status dpp_send_refresh_gamepad(
    dpp_device *device, uint8_t idx, dpp_refresh_gamepad_callback callback, void *user_data, uint32_t timeout_ms, uint64_t *id
);
DPP_C_API dpp_refresh_gamepad_response dpp_send_refresh_gamepad_sync(
    dpp_device *device, uint8_t idx, uint32_t timeout_ms
);
DPP_C_API dpp_status dpp_send_get_connected_gamepads(
    dpp_device *device, dpp_get_connected_gamepads_callback callback, void *user_data, uint32_t timeout_ms, uint64_t *id
);
DPP_C_API dpp_get_connected_gamepads_response dpp_send_get_connected_gamepads_sync(
    dpp_device *device, uint32_t timeout_ms
);

#ifdef __cplusplus
}
#endif

#endif // DREAM_PICO_PORT_API_H
