#include "DreamPicoPortApi.h"

#undef NDEBUG
#include <assert.h>

int main(void)
{
    dpp_filter filter;
    dpp_filter_init(&filter);
    assert(filter.id_vendor == 0x1209);
    assert(dpp_connect(NULL, NULL, NULL) == DPP_INVALID_ARGUMENT);
    assert(dpp_last_error()[0] != '\0');
    assert(dpp_send_maple(NULL, NULL, 0, 0, NULL, NULL, 0, NULL) == DPP_INVALID_ARGUMENT);
    assert(dpp_send_maple_sync(NULL, NULL, 0, 0, 0).status == DPP_INVALID_ARGUMENT);
    assert(dpp_send_maple32(NULL, NULL, 0, 0, NULL, NULL, 0, NULL) == DPP_INVALID_ARGUMENT);
    assert(dpp_send_maple32_sync(NULL, NULL, 0, 0, 0).status == DPP_INVALID_ARGUMENT);
    assert(dpp_send_player_reset(NULL, 0, NULL, NULL, 0, NULL) == DPP_INVALID_ARGUMENT);
    assert(dpp_send_player_reset_sync(NULL, 0, 0).status == DPP_INVALID_ARGUMENT);
    assert(dpp_send_change_player_display(NULL, 0, 0, NULL, NULL, 0, NULL) == DPP_INVALID_ARGUMENT);
    assert(dpp_send_change_player_display_sync(NULL, 0, 0, 0).status == DPP_INVALID_ARGUMENT);
    assert(dpp_send_get_dc_summary(NULL, 0, NULL, NULL, 0, NULL) == DPP_INVALID_ARGUMENT);
    assert(dpp_send_get_dc_summary_sync(NULL, 0, 0).status == DPP_INVALID_ARGUMENT);
    assert(dpp_send_get_interface_version(NULL, NULL, NULL, 0, NULL) == DPP_INVALID_ARGUMENT);
    assert(dpp_send_get_interface_version_sync(NULL, 0).status == DPP_INVALID_ARGUMENT);
    assert(dpp_send_get_controller_state(NULL, 0, NULL, NULL, 0, NULL) == DPP_INVALID_ARGUMENT);
    assert(dpp_send_get_controller_state_sync(NULL, 0, 0).status == DPP_INVALID_ARGUMENT);
    assert(dpp_send_refresh_gamepad(NULL, 0, NULL, NULL, 0, NULL) == DPP_INVALID_ARGUMENT);
    assert(dpp_send_refresh_gamepad_sync(NULL, 0, 0).status == DPP_INVALID_ARGUMENT);
    assert(dpp_send_get_connected_gamepads(NULL, NULL, NULL, 0, NULL) == DPP_INVALID_ARGUMENT);
    assert(dpp_send_get_connected_gamepads_sync(NULL, 0).status == DPP_INVALID_ARGUMENT);
    return 0;
}
