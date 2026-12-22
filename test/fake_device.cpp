#include "DppLibusbDeviceImp.hpp"

namespace dpp_api {
DppLibusbDeviceImp::DppLibusbDeviceImp(
    const std::string& serial, std::unique_ptr<libusb_device_descriptor>&& desc,
    std::unique_ptr<libusb_context, LibusbContextDeleter>&& context,
    std::shared_ptr<libusb_device_handle>&& handle)
    : mSerial(serial), mDesc(std::move(desc)), mLibusbContext(std::move(context)),
      mLibusbDeviceHandle(std::move(handle)) {}

DppLibusbDeviceImp::~DppLibusbDeviceImp() { disconnect(); }

std::unique_ptr<DppLibusbDeviceImp> DppLibusbDeviceImp::find(const DppDevice::Filter&)
{
    return std::make_unique<DppLibusbDeviceImp>("fake", nullptr, nullptr, nullptr);
}
std::unique_ptr<DppLibusbDeviceImp> DppLibusbDeviceImp::open(intptr_t) { return find({}); }
std::uint32_t DppLibusbDeviceImp::getCount(const DppDevice::Filter&) { return 1; }
const std::string& DppLibusbDeviceImp::getSerial() const { return mSerial; }
std::array<std::uint8_t, 3> DppLibusbDeviceImp::getVersion() const { return {1, 2, 3}; }
std::string DppLibusbDeviceImp::getLastErrorStr() const { return "fake device error"; }
void DppLibusbDeviceImp::setExternalError(const char *) {}
int DppLibusbDeviceImp::getInterfaceNumber() const { return 2; }
std::uint8_t DppLibusbDeviceImp::getEpIn() const { return 0x81; }
std::uint8_t DppLibusbDeviceImp::getEpOut() const { return 1; }
DppDeviceImp::ReadInitResult DppLibusbDeviceImp::readInit() { return ReadInitResult::kSuccessAsync; }
void DppLibusbDeviceImp::readLoop() {}
void DppLibusbDeviceImp::stopRead() { stopProcessing(); }
bool DppLibusbDeviceImp::closeInterface() { stopProcessing(); return true; }

bool DppLibusbDeviceImp::send(std::uint8_t *data, int length, unsigned int)
{
    std::size_t offset = 8;
    std::uint64_t address = 0;
    unsigned shift = 0;
    do {
        address |= static_cast<std::uint64_t>(data[offset] & 0x7f) << shift;
        shift += 7;
    } while (data[offset++] & 0x80);
    uint8_t cmd = data[offset++];
    std::vector<uint8_t> payload(data + offset, data + length - 2);
    std::vector<uint8_t> result;
    if (cmd == '0' && !payload.empty() && payload[0] == 0xff) return true;
    uint8_t response_cmd = msg::rx::Msg::kCmdSuccess;
    if (cmd == '0') result = payload;
    else if (cmd == 'X' && !payload.empty()) {
        switch (payload[0]) {
        case 0x05: result.assign(payload.begin() + 1, payload.end()); break;
        case '-': if (payload.size() != 1) response_cmd = msg::rx::Msg::kCmdInvalid; result = {4}; break;
        case 'P': if (payload != std::vector<uint8_t>({'P', 1, 3})) response_cmd = msg::rx::Msg::kCmdInvalid; break;
        case 'G': if (payload != std::vector<uint8_t>({'G', 1})) response_cmd = msg::rx::Msg::kCmdInvalid; break;
        case 'V': result = {3, 5}; break;
        case 'R':
            if (payload != std::vector<uint8_t>({'R', 3})) response_cmd = msg::rx::Msg::kCmdInvalid;
            result = {1, 2, 3, 4, 5, 6, 8, 0x01, 0x02, 0, 0, 7}; break;
        case 'O': result = {2, 1}; break;
        case '?':
            result = {'|', 0x12, 0x34, 0x56, 0x78, '|', 0, 0, 0, 42,
                      '|', 0, 0, 0, 1, '|', 0, 0, 0, 2, ';', ';',
                      '|', 0, 0, 0, 3, '|', 0, 0, 0, 4, ';'};
            break;
        default: break;
        }
    } else result = payload;
    auto packet = pack(address, response_cmd, result);
    handleReceive(packet.data(), static_cast<int>(packet.size()));
    return true;
}
}
