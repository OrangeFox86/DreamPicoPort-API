#include "DreamPicoPortApi.h"

#undef NDEBUG
#include <assert.h>
#include <string.h>

void test_response_threads(dpp_device *device);

static void check_raw(int16_t cmd, const uint8_t *payload, size_t size, void *user_data)
{
    int *called = user_data;
    assert(cmd == DPP_CMD_SUCCESS && size == 1 && payload[0] == 9);
    *called = 1;
}

static void check_disconnect(const char *reason, void *user_data)
{
    int *called = user_data;
    assert(reason && !reason[0]);
    *called = 1;
}

static void check_maple(dpp_status status, const dpp_maple_response *response, void *user_data)
{
    int *called = user_data;
    assert(status == DPP_OK && response->status == DPP_OK && response->cmd == DPP_CMD_SUCCESS);
    assert(response->count == 4 && response->packet[0] == 1);
    *called = 1;
}

static void check_maple32(dpp_status status, const dpp_maple32_response *response, void *user_data)
{
    int *called = user_data;
    assert(status == DPP_OK && response->cmd == DPP_CMD_SUCCESS);
    assert(response->count == 1 && response->packet[0] == 0x12345678);
    *called = 1;
}

static void check_reset(dpp_status status, const dpp_player_reset_response *response, void *user_data)
{
    int *called = user_data;
    assert(status == DPP_OK && response->cmd == DPP_CMD_SUCCESS && response->num_reset == 4);
    *called = 1;
}

static void check_display(dpp_status status, const dpp_change_player_display_response *response, void *user_data)
{
    int *called = user_data;
    assert(status == DPP_OK && response->cmd == DPP_CMD_SUCCESS);
    *called = 1;
}

static void check_summary(dpp_status status, const dpp_get_dc_summary_response *response, void *user_data)
{
    int *called = user_data;
    assert(status == DPP_OK && response->cmd == DPP_CMD_SUCCESS && response->count == 3);
    assert(response->peripherals[0].count == 2);
    assert(response->peripherals[0].functions[0].code == 0x12345678);
    assert(response->peripherals[0].functions[0].definition == 42);
    assert(response->peripherals[0].functions[1].code == 1);
    assert(response->peripherals[0].functions[1].definition == 2);
    assert(response->peripherals[1].count == 0);
    assert(response->peripherals[2].count == 1 && response->peripherals[2].functions[0].code == 3);
    assert(response->peripherals[2].functions[0].definition == 4);
    *called = 1;
}

static void check_version(dpp_status status, const dpp_get_interface_version_response *response, void *user_data)
{
    int *called = user_data;
    assert(status == DPP_OK && response->cmd == DPP_CMD_SUCCESS && response->major == 3 && response->minor == 5);
    *called = 1;
}

static void check_controller(dpp_status status, const dpp_get_controller_state_response *response, void *user_data)
{
    int *called = user_data;
    assert(status == DPP_OK && response->cmd == DPP_CMD_SUCCESS);
    assert(response->state.x == 1 && response->state.hat == 8 && response->state.buttons == 0x201 && response->state.pad == 7);
    *called = 1;
}

static void check_refresh(dpp_status status, const dpp_refresh_gamepad_response *response, void *user_data)
{
    int *called = user_data;
    assert(status == DPP_OK && response->cmd == DPP_CMD_SUCCESS);
    *called = 1;
}

static void check_gamepads(dpp_status status, const dpp_get_connected_gamepads_response *response, void *user_data)
{
    int *called = user_data;
    assert(status == DPP_OK && response->cmd == DPP_CMD_SUCCESS);
    assert(response->states[0] == 2 && response->states[1] == 1 && response->states[2] == 0 && response->states[3] == 0);
    *called = 1;
}

static void check_disconnected_response(dpp_status status, const dpp_maple_response *response, void *user_data)
{
    int *called = user_data;
    assert(status == DPP_OK && response->cmd == DPP_CMD_DISCONNECT);
    *called = 1;
}

static void check_all_typed_functions(dpp_device *device)
{
    int called[9] = {0};
    uint8_t bytes[] = {1, 2, 3, 4};
    uint32_t word = 0x12345678;
    dpp_maple32_response response;
    uint64_t id;
    int i;

    assert(dpp_send_maple(device, bytes, 4, 1, check_maple, &called[0], 1000, &id) == DPP_OK && id);
    assert(dpp_send_maple32(device, &word, 1, 0, check_maple32, &called[1], 1000, &id) == DPP_OK && id);
    assert(dpp_send_player_reset(device, -1, check_reset, &called[2], 1000, &id) == DPP_OK && id);
    assert(dpp_send_change_player_display(device, 1, 3, check_display, &called[3], 1000, &id) == DPP_OK && id);
    assert(dpp_send_get_dc_summary(device, 0, check_summary, &called[4], 1000, &id) == DPP_OK && id);
    assert(dpp_send_get_interface_version(device, check_version, &called[5], 1000, &id) == DPP_OK && id);
    assert(dpp_send_get_controller_state(device, 3, check_controller, &called[6], 1000, &id) == DPP_OK && id);
    assert(dpp_send_refresh_gamepad(device, 1, check_refresh, &called[7], 1000, &id) == DPP_OK && id);
    assert(dpp_send_get_connected_gamepads(device, check_gamepads, &called[8], 1000, &id) == DPP_OK && id);
    response = dpp_send_maple32_sync(device, &word, 1, 0, 1000);
    assert(response.status == DPP_OK && response.cmd == DPP_CMD_SUCCESS && response.count == 1 && response.packet[0] == word);
    for (i = 0; i < 9; ++i) assert(called[i]);

    id = 42;
    assert(dpp_send_maple(device, NULL, 4, 0, NULL, NULL, 1000, &id) == DPP_INVALID_ARGUMENT && id == 0);
    response = dpp_send_maple32_sync(device, &word, 0, 0, 1000);
    assert(response.status == DPP_INVALID_ARGUMENT && response.cmd == DPP_CMD_SEND_FAILURE);
    assert(response.packet == NULL && response.count == 0 && dpp_last_error()[0]);
    assert(dpp_send_change_player_display(device, 0, 4, NULL, NULL, 1000, &id) == DPP_INVALID_ARGUMENT);
    assert(dpp_send_get_controller_state(device, 4, NULL, NULL, 1000, &id) == DPP_INVALID_ARGUMENT);
}

int main(void)
{
    dpp_filter filter;
    dpp_device *device = NULL;
    dpp_get_interface_version_response version;
    dpp_maple_response maple;
    dpp_get_dc_summary_response summary;
    dpp_get_controller_state_response controller;
    dpp_get_connected_gamepads_response gamepads;
    dpp_player_reset_response reset;
    dpp_change_player_display_response display;
    dpp_refresh_gamepad_response refresh;
    dpp_raw_response raw;
    dpp_count_result count;
    dpp_device_result found;
    uint64_t id;
    size_t n;
    char name[5];
    int called = 0;
    int disconnected = 0;

    dpp_filter_init(&filter);
    assert(filter.id_vendor == 0x1209 && filter.min_bcd_device == 0x0121);
    count = dpp_get_count(NULL);
    assert(count.status == DPP_OK && count.count == 1);
    found = dpp_find(&filter);
    assert(found.status == DPP_OK && found.device);
    device = found.device;
    assert(dpp_get_serial(device, NULL, 0, &n) == DPP_OK && n == 5);
    assert(dpp_get_serial(device, name, 4, &n) == DPP_INVALID_ARGUMENT);
    assert(dpp_get_serial(device, name, sizeof(name), &n) == DPP_OK && !strcmp(name, "fake"));
    version = dpp_send_get_interface_version_sync(device, 100);
    assert(version.status == DPP_DEVICE_ERROR && version.cmd == DPP_CMD_SEND_FAILURE && dpp_last_error()[0]);
    assert(dpp_connect(device, check_disconnect, &disconnected) == DPP_OK);
    check_all_typed_functions(device);
    test_response_threads(device);

    version = dpp_send_get_interface_version_sync(device, 1000);
    assert(version.status == DPP_OK && version.cmd == DPP_CMD_SUCCESS && version.major == 3 && version.minor == 5);
    {
        uint8_t bytes[] = {1, 2, 3, 4};
        maple = dpp_send_maple_sync(device, bytes, 4, 1, 1000);
        assert(maple.status == DPP_OK && maple.count == 4 && !memcmp(bytes, maple.packet, 4));
        maple = dpp_send_maple_sync(device, bytes, 3, 1, 1000);
        assert(maple.status == DPP_INVALID_ARGUMENT && maple.cmd == DPP_CMD_SEND_FAILURE && !maple.packet && !maple.count);
    }
    summary = dpp_send_get_dc_summary_sync(device, 0, 1000);
    assert(summary.status == DPP_OK && summary.count == 3 && summary.peripherals[0].count == 2 && summary.peripherals[1].count == 0);
    assert(summary.peripherals[0].functions[0].code == 0x12345678);
    assert(summary.peripherals[0].functions[0].definition == 42);
    assert(summary.peripherals[0].functions[1].code == 1 && summary.peripherals[0].functions[1].definition == 2);
    assert(summary.peripherals[2].count == 1 && summary.peripherals[2].functions[0].code == 3);
    assert(summary.peripherals[2].functions[0].definition == 4);
    controller = dpp_send_get_controller_state_sync(device, 3, 1000);
    assert(controller.status == DPP_OK && controller.state.x == 1 && controller.state.hat == 8 &&
           controller.state.buttons == 0x201 && controller.state.pad == 7);
    gamepads = dpp_send_get_connected_gamepads_sync(device, 1000);
    assert(gamepads.status == DPP_OK && gamepads.states[0] == 2 && gamepads.states[1] == 1 &&
           gamepads.states[2] == 0 && gamepads.states[3] == 0);
    assert(controller.state.buttons == 0x201 && version.major == 3 && version.minor == 5);
    reset = dpp_send_player_reset_sync(device, -2, 1000);
    assert(reset.status == DPP_INVALID_ARGUMENT && reset.cmd == DPP_CMD_SEND_FAILURE && reset.num_reset == 0);
    reset = dpp_send_player_reset_sync(device, -1, 1000);
    assert(reset.status == DPP_OK && reset.cmd == DPP_CMD_SUCCESS && reset.num_reset == 4);
    display = dpp_send_change_player_display_sync(device, 1, 3, 1000);
    assert(display.status == DPP_OK && display.cmd == DPP_CMD_SUCCESS);
    summary = dpp_send_get_dc_summary_sync(device, 4, 1000);
    assert(summary.status == DPP_INVALID_ARGUMENT && !summary.peripherals && !summary.count);
    refresh = dpp_send_refresh_gamepad_sync(device, 4, 1000);
    assert(refresh.status == DPP_INVALID_ARGUMENT && refresh.cmd == DPP_CMD_SEND_FAILURE);
    refresh = dpp_send_refresh_gamepad_sync(device, 1, 1000);
    assert(refresh.status == DPP_OK && refresh.cmd == DPP_CMD_SUCCESS);
    {
        uint8_t bytes[] = {0xff, 0, 0, 0};
        maple = dpp_send_maple_sync(device, bytes, 4, 0, 5);
        assert(maple.status == DPP_OK && maple.cmd == DPP_CMD_TIMEOUT && maple.count == 0);
    }
    {
        uint8_t value = 9;
        called = 0;
        assert(dpp_send_raw(device, 'Z', &value, 1, check_raw, &called, 1000, &id) == DPP_OK);
        version = dpp_send_get_interface_version_sync(device, 1000);
        assert(version.status == DPP_OK);
        assert(called);
        raw = dpp_send_raw_sync(device, 'Z', NULL, 0, 1000);
        assert(raw.status == DPP_OK && raw.cmd == DPP_CMD_SUCCESS && raw.size == 0);
        raw = dpp_send_raw_sync(device, 'Z', &value, 1, 1000);
        assert(raw.status == DPP_OK && raw.cmd == DPP_CMD_SUCCESS);
        assert(raw.size == 1 && raw.payload[0] == value);
        value = 0xff;
        raw = dpp_send_raw_sync(device, '0', &value, 1, 5);
        assert(raw.status == DPP_OK && raw.cmd == DPP_CMD_TIMEOUT);
        assert(raw.payload == NULL && raw.size == 0);
        raw = dpp_send_raw_sync(device, 'Z', NULL, 1, 1000);
        assert(raw.status == DPP_INVALID_ARGUMENT && raw.cmd == DPP_CMD_SEND_FAILURE);
        assert(raw.payload == NULL && raw.size == 0);
    }
    {
        uint8_t bytes[] = {0xff, 0, 0, 0};
        called = 0;
        assert(dpp_send_maple(device, bytes, 4, 0, check_disconnected_response, &called, 10000, &id) == DPP_OK);
        assert(dpp_disconnect(device) == DPP_OK);
        assert(called && disconnected);
    }
    id = 42;
    assert(dpp_send_get_interface_version(device, check_version, &called, 1000, &id) == DPP_DEVICE_ERROR && id == 0);
    dpp_destroy(device);
    return 0;
}
