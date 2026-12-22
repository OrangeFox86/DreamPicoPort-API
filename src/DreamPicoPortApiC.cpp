//! @file Implements the C interface within DreamPicoPortApi.h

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

#include "DreamPicoPortApi.h"
#include "DreamPicoPortApi.hpp"

#include <algorithm>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <exception>
#include <memory>
#include <mutex>
#include <new>

using namespace dpp_api;

struct dpp_device
{
    std::unique_ptr<DppDevice> device;
};

namespace
{

struct response_storage
{
    virtual ~response_storage() = default;
};

thread_local std::unique_ptr<response_storage> last_response;

template<typename Holder>
struct sync_result
{
    std::mutex mutex;
    std::condition_variable cv;
    bool done = false;
    std::unique_ptr<Holder> response;
    dpp_status status = DPP_OK;
};

struct raw_response_holder : response_storage
{
    std::vector<uint8_t> payload;
    dpp_raw_response view{};

    raw_response_holder(int16_t cmd, std::vector<uint8_t>& data) : payload(data)
    {
        view = {DPP_OK, cmd, payload.data(), payload.size()};
    }
};

thread_local char last_error[512] = "";

dpp_status error(dpp_status status, const char *text)
{
    std::snprintf(last_error, sizeof(last_error), "%s", text);
    return status;
}

template<typename F>
dpp_status guarded(F&& fn)
{
    last_error[0] = '\0';
    try { return fn(); }
    catch (const std::bad_alloc&) { return error(DPP_OUT_OF_MEMORY, "Out of memory"); }
    catch (const std::exception& e) { return error(DPP_EXCEPTION, e.what()); }
    catch (...) { return error(DPP_EXCEPTION, "Unknown C++ exception"); }
}

dpp_status invalid()
{
    return error(DPP_INVALID_ARGUMENT, "Invalid argument");
}

DppDevice::Filter convert_filter(const dpp_filter *filter)
{
    DppDevice::Filter result;
    if (filter)
    {
        result.serial = filter->serial ? filter->serial : "";
        result.idx = filter->idx;
        result.idVendor = filter->id_vendor;
        result.idProduct = filter->id_product;
        result.minBcdDevice = filter->min_bcd_device;
        result.maxBcdDevice = filter->max_bcd_device;
    }
    return result;
}

dpp_status device_error(dpp_device *device)
{
    const std::string text = device->device->getLastErrorStr();
    return error(DPP_DEVICE_ERROR, text.empty() ? "Device operation failed" : text.c_str());
}

dpp_status copy_string(const std::string& value, char *buffer, size_t capacity, size_t *required)
{
    if (!required || (!buffer && capacity)) return invalid();
    *required = value.size() + 1;
    if (!buffer) return DPP_OK;
    if (capacity < *required) return error(DPP_INVALID_ARGUMENT, "Buffer too small");
    std::memcpy(buffer, value.c_str(), *required);
    return DPP_OK;
}

dpp_maple_response make_view(const msg::rx::Maple& v)
{
    return {DPP_OK, v.cmd, v.packet.data(), v.packet.size()};
}

dpp_maple32_response make_view(const msg::rx::Maple32& v)
{
    return {DPP_OK, v.cmd, v.packet.data(), v.packet.size()};
}

dpp_player_reset_response make_view(const msg::rx::PlayerReset& v) { return {DPP_OK, v.cmd, v.numReset}; }

dpp_change_player_display_response make_view(const msg::rx::ChangePlayerDisplay& v) { return {DPP_OK, v.cmd}; }

dpp_get_interface_version_response make_view(const msg::rx::GetInterfaceVersion& v)
{
    return {DPP_OK, v.cmd, v.verMajor, v.verMinor};
}

dpp_get_controller_state_response make_view(const msg::rx::GetControllerState& v)
{
    const auto& s = v.controllerState;
    return {DPP_OK, v.cmd, {s.x, s.y, s.z, s.rz, s.rx, s.ry, static_cast<uint8_t>(s.hat), s.buttons, s.pad}};
}

dpp_refresh_gamepad_response make_view(const msg::rx::RefreshGamepad& v) { return {DPP_OK, v.cmd}; }

dpp_get_connected_gamepads_response make_view(const msg::rx::GetConnectedGamepads& v)
{
    dpp_get_connected_gamepads_response response{};
    response.cmd = v.cmd;
    for (size_t i = 0; i < 4; ++i) response.states[i] = static_cast<uint8_t>(v.gamepadConnectionStates[i]);
    return response;
}

template<typename Rx>
struct response_holder : response_storage
{
    Rx value{};
    decltype(make_view(value)) view{};

    response_holder(int16_t cmd, std::vector<uint8_t>& payload)
    {
        value.set(cmd, payload);
        view = make_view(value);
    }
};

template<>
struct response_holder<msg::rx::GetDcSummary> : response_storage
{
    msg::rx::GetDcSummary value{};
    std::vector<std::vector<dpp_summary_function>> functions;
    std::vector<dpp_summary_peripheral> peripherals;
    dpp_get_dc_summary_response view{};

    response_holder(int16_t cmd, std::vector<uint8_t>& payload)
    {
        value.set(cmd, payload);
        functions.resize(value.summary.size());
        peripherals.reserve(value.summary.size());
        for (size_t i = 0; i < value.summary.size(); ++i)
        {
            for (const auto& pair : value.summary[i])
            {
                functions[i].push_back({pair[0], pair[1]});
            }
            peripherals.push_back({functions[i].data(), functions[i].size()});
        }
        view = {DPP_OK, cmd, peripherals.data(), peripherals.size()};
    }
};

template<typename Tx, typename Prepare, typename Callback>
dpp_status send_typed(
    dpp_device *device,
    Prepare prepare,
    Callback callback,
    void *user_data,
    uint32_t timeout_ms,
    uint64_t *id
) {
    return guarded(
        [&]
        {
            if (!device || !id) return invalid();
            *id = 0;
            Tx tx{};
            dpp_status status = prepare(tx);
            if (status != DPP_OK) return status;
            auto packed = tx.get();
            std::function<void(int16_t, std::vector<uint8_t>&)> fn;
            if (callback) fn = [callback, user_data](int16_t cmd, std::vector<uint8_t>& payload)
            {
                using holder = response_holder<typename Tx::ResponseType>;
                std::unique_ptr<holder> response;
                dpp_status status = guarded(
                    [&]
                    {
                        response = std::make_unique<holder>(cmd, payload);
                        return DPP_OK;
                    }
                );
                callback(status, response ? &response->view : nullptr, user_data);
            };
            *id = device->device->send(packed.first, packed.second, fn, timeout_ms);
            return *id ? DPP_OK : device_error(device);
        }
    );
}

template<typename Tx, typename Prepare>
auto send_typed_sync(dpp_device *device, Prepare prepare, uint32_t timeout_ms)
{
    using holder = response_holder<typename Tx::ResponseType>;
    decltype(holder::view) response{};
    response.cmd = DPP_CMD_SEND_FAILURE;
    response.status = guarded(
        [&]
        {
            last_response.reset();
            if (!device) return invalid();
            Tx tx{};
            dpp_status status = prepare(tx);
            if (status != DPP_OK) return status;
            auto packed = tx.get();
            auto result = std::make_shared<sync_result<holder>>();
            auto id = device->device->send(
                packed.first, packed.second,
                [result](int16_t cmd, std::vector<uint8_t>& payload)
                {
                    std::lock_guard<std::mutex> lock(result->mutex);
                    result->status = guarded([&] {
                        result->response = std::make_unique<holder>(cmd, payload);
                        return DPP_OK;
                    });
                    result->done = true;
                    result->cv.notify_one();
                },
                timeout_ms
            );
            if (!id) return device_error(device);
            std::unique_lock<std::mutex> lock(result->mutex);
            result->cv.wait(lock, [&] { return result->done; });
            if (result->status != DPP_OK) return error(result->status, "Could not construct response");
            response = result->response->view;
            last_response = std::move(result->response);
            return DPP_OK;
        }
    );
    return response;
}

template<typename Tx, typename Element>
dpp_status prepare_maple(Tx& tx, const Element *packet, size_t count, size_t minimum, int emu)
{
    if (!packet || count < minimum) return invalid();
    tx.packet.assign(packet, packet + count);
    tx.emu = emu != 0;
    return DPP_OK;
}

template<typename Tx>
dpp_status prepare_index(Tx& tx, uint8_t idx)
{
    if (idx > 3) return invalid();
    tx.idx = idx;
    return DPP_OK;
}

dpp_status prepare_reset(msg::tx::PlayerReset& tx, int8_t idx)
{
    if (idx < -1 || idx > 3) return invalid();
    tx.idx = idx;
    return DPP_OK;
}

dpp_status prepare_display(msg::tx::ChangePlayerDisplay& tx, uint8_t idx, uint8_t to_idx)
{
    if (idx > 3 || to_idx > 3) return invalid();
    tx.idx = idx;
    tx.toIdx = to_idx;
    return DPP_OK;
}

} // namespace



extern "C" {
const char *dpp_last_error(void) { return last_error; }

void dpp_filter_init(dpp_filter *filter)
{
    if (!filter) { invalid(); return; }
    *filter = {nullptr, 0, 0x1209, 0x2f07, 0x0121, 0xffff};
    last_error[0] = '\0';
}

dpp_device_result dpp_find(const dpp_filter *filter)
{
    dpp_device_result result{DPP_OK, nullptr};
    result.status = guarded(
        [&]
        {
            auto device = DppDevice::find(convert_filter(filter));
            if (!device) return error(DPP_DEVICE_ERROR, "Device not found");
            result.device = new dpp_device{std::move(device)};
            return DPP_OK;
        }
    );
    return result;
}

dpp_device_result dpp_open(intptr_t fd)
{
    dpp_device_result result{DPP_OK, nullptr};
    result.status = guarded(
        [&]
        {
            auto device = DppDevice::open(fd);
            if (!device) return error(DPP_DEVICE_ERROR, "Could not open device");
            result.device = new dpp_device{std::move(device)};
            return DPP_OK;
        }
    );
    return result;
}

dpp_count_result dpp_get_count(const dpp_filter *filter)
{
    dpp_count_result result{DPP_OK, 0};
    result.status = guarded(
        [&]
        {
            result.count = DppDevice::getCount(convert_filter(filter));
            return DPP_OK;
        }
    );
    return result;
}

void dpp_set_max_addr(uint64_t max_addr) { DppDevice::setMaxAddr(max_addr); }

void dpp_destroy(dpp_device *device) { delete device; }

dpp_status dpp_get_serial(dpp_device *device, char *buffer, size_t capacity, size_t *required)
{
    return guarded(
        [&] { return device ? copy_string(device->device->getSerial(), buffer, capacity, required) : invalid(); }
    );
}

dpp_status dpp_get_device_error(dpp_device *device, char *buffer, size_t capacity, size_t *required)
{
    return guarded(
        [&] { return device ? copy_string(device->device->getLastErrorStr(), buffer, capacity, required) : invalid(); }
    );
}

dpp_version_result dpp_get_version(dpp_device *device)
{
    dpp_version_result result{DPP_OK, {0, 0, 0}};
    result.status = guarded(
        [&]
        {
            if (!device) return invalid();
            auto v = device->device->getVersion();
            std::copy(v.begin(), v.end(), result.version);
            return DPP_OK;
        }
    );
    return result;
}

dpp_status dpp_connect(dpp_device *device, dpp_disconnect_callback callback, void *user_data)
{
    return guarded(
        [&]
        {
            if (!device) return invalid();
            std::function<void(std::string&)> fn;
            if (callback) fn = [callback, user_data](std::string& reason) { callback(reason.c_str(), user_data); };
            return device->device->connect(fn) ? DPP_OK : device_error(device);
        }
    );
}

dpp_status dpp_disconnect(dpp_device *device)
{
    return guarded(
        [&]
        {
            if (!device) return invalid();
            return device->device->disconnect() ? DPP_OK : device_error(device);
        }
    );
}

dpp_int_result dpp_is_connected(dpp_device *device)
{
    dpp_int_result result{DPP_OK, 0};
    result.status = guarded([&] { if (!device) return invalid(); result.value = device->device->isConnected(); return DPP_OK; });
    return result;
}

dpp_size_result dpp_get_num_waiting(dpp_device *device)
{
    dpp_size_result result{DPP_OK, 0};
    result.status = guarded([&] { if (!device) return invalid(); result.value = device->device->getNumWaiting(); return DPP_OK; });
    return result;
}

dpp_int_result dpp_get_interface_number(dpp_device *device)
{
    dpp_int_result result{DPP_OK, 0};
    result.status = guarded([&] { if (!device) return invalid(); result.value = device->device->getInterfaceNumber(); return DPP_OK; });
    return result;
}

dpp_u8_result dpp_get_ep_in(dpp_device *device)
{
    dpp_u8_result result{DPP_OK, 0};
    result.status = guarded([&] { if (!device) return invalid(); result.value = device->device->getEpIn(); return DPP_OK; });
    return result;
}

dpp_u8_result dpp_get_ep_out(dpp_device *device)
{
    dpp_u8_result result{DPP_OK, 0};
    result.status = guarded([&] { if (!device) return invalid(); result.value = device->device->getEpOut(); return DPP_OK; });
    return result;
}

dpp_status dpp_send_raw(
    dpp_device *device,
    uint8_t cmd,
    const uint8_t *payload,
    size_t size,
    dpp_raw_callback callback,
    void *user_data,
    uint32_t timeout_ms,
    uint64_t *id
) {
    return guarded(
        [&]
        {
            if (!device || !id || (!payload && size)) return invalid();
            *id = 0;
            std::vector<uint8_t> bytes;
            if (size) bytes.assign(payload, payload + size);
            std::function<void(int16_t, std::vector<uint8_t>&)> fn;
            if (callback) fn =
                [callback, user_data](int16_t response, std::vector<uint8_t>& data)
                {
                    callback(response, data.data(), data.size(), user_data);
                };
            *id = device->device->send(cmd, bytes, fn, timeout_ms);
            return *id ? DPP_OK : device_error(device);
        }
    );
}

dpp_raw_response dpp_send_raw_sync(
    dpp_device *device,
    uint8_t cmd,
    const uint8_t *payload,
    size_t size,
    uint32_t timeout_ms
) {
    dpp_raw_response response{DPP_OK, DPP_CMD_SEND_FAILURE, nullptr, 0};
    response.status = guarded(
        [&]
        {
            last_response.reset();
            if (!device || (!payload && size)) return invalid();
            std::vector<uint8_t> bytes;
            if (size) bytes.assign(payload, payload + size);
            auto result = std::make_shared<sync_result<raw_response_holder>>();
            auto id = device->device->send(
                cmd, bytes,
                [result](int16_t response_cmd, std::vector<uint8_t>& response_payload)
                {
                    std::lock_guard<std::mutex> lock(result->mutex);
                    result->status = guarded([&] {
                        result->response = std::make_unique<raw_response_holder>(response_cmd, response_payload);
                        return DPP_OK;
                    });
                    result->done = true;
                    result->cv.notify_one();
                },
                timeout_ms
            );
            if (!id) return device_error(device);
            std::unique_lock<std::mutex> lock(result->mutex);
            result->cv.wait(lock, [&] { return result->done; });
            if (result->status != DPP_OK) return error(result->status, "Could not construct raw response");
            response = result->response->view;
            last_response = std::move(result->response);
            return DPP_OK;
        }
    );
    return response;
}

dpp_status dpp_send_maple(
    dpp_device *device,
    const uint8_t *bytes,
    size_t count,
    int emu,
    dpp_maple_callback callback,
    void *user_data,
    uint32_t timeout_ms,
    uint64_t *id
) {
    return send_typed<msg::tx::Maple>(
        device,
        [&](auto& tx) { return prepare_maple(tx, bytes, count, 4, emu); },
        callback,
        user_data,
        timeout_ms,
        id
    );
}

dpp_maple_response dpp_send_maple_sync(
    dpp_device *device,
    const uint8_t *bytes,
    size_t count,
    int emu,
    uint32_t timeout_ms
) {
    return send_typed_sync<msg::tx::Maple>(
        device,
        [&](auto& tx) { return prepare_maple(tx, bytes, count, 4, emu); },
        timeout_ms
    );
}

dpp_status dpp_send_maple32(
    dpp_device *device,
    const uint32_t *words,
    size_t count,
    int emu,
    dpp_maple32_callback callback,
    void *user_data,
    uint32_t timeout_ms,
    uint64_t *id
) {
    return send_typed<msg::tx::Maple32>(
        device,
        [&](auto& tx) { return prepare_maple(tx, words, count, 1, emu); },
        callback,
        user_data,
        timeout_ms,
        id
    );
}

dpp_maple32_response dpp_send_maple32_sync(
    dpp_device *device,
    const uint32_t *words,
    size_t count,
    int emu,
    uint32_t timeout_ms
) {
    return send_typed_sync<msg::tx::Maple32>(
        device,
        [&](auto& tx) { return prepare_maple(tx, words, count, 1, emu); },
        timeout_ms
    );
}

dpp_status dpp_send_player_reset(
    dpp_device *device,
    int8_t idx,
    dpp_player_reset_callback callback,
    void *user_data,
    uint32_t timeout_ms,
    uint64_t *id
) {
    return send_typed<msg::tx::PlayerReset>(
        device, [&](auto& tx) { return prepare_reset(tx, idx); },
        callback,
        user_data,
        timeout_ms,
        id
    );
}

dpp_player_reset_response dpp_send_player_reset_sync(dpp_device *device, int8_t idx, uint32_t timeout_ms)
{
    return send_typed_sync<msg::tx::PlayerReset>(device, [&](auto& tx) { return prepare_reset(tx, idx); }, timeout_ms);
}

dpp_status dpp_send_change_player_display(
    dpp_device *device,
    uint8_t idx,
    uint8_t to_idx,
    dpp_change_player_display_callback callback,
    void *user_data,
    uint32_t timeout_ms,
    uint64_t *id
) {
    return send_typed<msg::tx::ChangePlayerDisplay>(
        device, [&](auto& tx) { return prepare_display(tx, idx, to_idx); },
        callback,
        user_data,
        timeout_ms,
        id
    );
}

dpp_change_player_display_response dpp_send_change_player_display_sync(
    dpp_device *device,
    uint8_t idx,
    uint8_t to_idx,
    uint32_t timeout_ms
) {
    return send_typed_sync<msg::tx::ChangePlayerDisplay>(
        device, [&](auto& tx) { return prepare_display(tx, idx, to_idx); },
        timeout_ms
    );
}

dpp_status dpp_send_get_dc_summary(
    dpp_device *device,
    uint8_t idx,
    dpp_get_dc_summary_callback callback,
    void *user_data,
    uint32_t timeout_ms,
    uint64_t *id
) {
    return send_typed<msg::tx::GetDcSummary>(
        device, [&](auto& tx) { return prepare_index(tx, idx); },
        callback,
        user_data,
        timeout_ms,
        id
    );
}

dpp_get_dc_summary_response dpp_send_get_dc_summary_sync(dpp_device *device, uint8_t idx, uint32_t timeout_ms)
{
    return send_typed_sync<msg::tx::GetDcSummary>(device, [&](auto& tx) { return prepare_index(tx, idx); }, timeout_ms);
}

dpp_status dpp_send_get_interface_version(
    dpp_device *device,
    dpp_get_interface_version_callback callback,
    void *user_data,
    uint32_t timeout_ms,
    uint64_t *id
) {
    return send_typed<msg::tx::GetInterfaceVersion>(
        device,
        [](auto&) { return DPP_OK; },
        callback,
        user_data,
        timeout_ms,
        id
    );
}

dpp_get_interface_version_response dpp_send_get_interface_version_sync(dpp_device *device, uint32_t timeout_ms)
{
    return send_typed_sync<msg::tx::GetInterfaceVersion>(device, [](auto&) { return DPP_OK; }, timeout_ms);
}

dpp_status dpp_send_get_controller_state(
    dpp_device *device,
    uint8_t idx,
    dpp_get_controller_state_callback callback,
    void *user_data,
    uint32_t timeout_ms,
    uint64_t *id
) {
    return send_typed<msg::tx::GetControllerState>(
        device, [&](auto& tx) { return prepare_index(tx, idx); },
        callback,
        user_data,
        timeout_ms,
        id
    );
}

dpp_get_controller_state_response dpp_send_get_controller_state_sync(
    dpp_device *device,
    uint8_t idx,
    uint32_t timeout_ms)
{
    return send_typed_sync<msg::tx::GetControllerState>(
        device,
        [&](auto& tx) { return prepare_index(tx, idx); },
        timeout_ms
    );
}

dpp_status dpp_send_refresh_gamepad(
    dpp_device *device,
    uint8_t idx,
    dpp_refresh_gamepad_callback callback,
    void *user_data,
    uint32_t timeout_ms,
    uint64_t *id
) {
    return send_typed<msg::tx::RefreshGamepad>(
        device, [&](auto& tx) { return prepare_index(tx, idx); },
        callback,
        user_data,
        timeout_ms,
        id
    );
}

dpp_refresh_gamepad_response dpp_send_refresh_gamepad_sync(dpp_device *device, uint8_t idx, uint32_t timeout_ms)
{
    return send_typed_sync<msg::tx::RefreshGamepad>(
        device,
        [&](auto& tx) { return prepare_index(tx, idx); },
        timeout_ms
    );
}

dpp_status dpp_send_get_connected_gamepads(
    dpp_device *device,
    dpp_get_connected_gamepads_callback callback,
    void *user_data,
    uint32_t timeout_ms,
    uint64_t *id
) {
    return send_typed<msg::tx::GetConnectedGamepads>(
        device, [](auto&) { return DPP_OK; },
        callback,
        user_data,
        timeout_ms,
        id
    );
}

dpp_get_connected_gamepads_response dpp_send_get_connected_gamepads_sync(dpp_device *device, uint32_t timeout_ms)
{
    return send_typed_sync<msg::tx::GetConnectedGamepads>(device, [](auto&) { return DPP_OK; }, timeout_ms);
}

} // extern "C"
