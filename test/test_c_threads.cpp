#include "DreamPicoPortApi.h"

#undef NDEBUG
#include <cassert>
#include <condition_variable>
#include <mutex>
#include <thread>

extern "C" void test_response_threads(dpp_device *device)
{
    std::mutex mutex;
    std::condition_variable cv;
    int ready = 0;
    auto run = [&](uint8_t first) {
        const uint8_t bytes[] = {first, 2, 3, 4};
        dpp_maple_response response = dpp_send_maple_sync(device, bytes, 4, 0, 1000);
        assert(response.status == DPP_OK);
        {
            std::unique_lock<std::mutex> lock(mutex);
            ++ready;
            cv.notify_all();
            cv.wait(lock, [&] { return ready == 2; });
        }
        assert(response.cmd == DPP_CMD_SUCCESS && response.count == 4);
        assert(response.packet[0] == first);
    };
    std::thread first(run, 0x11);
    std::thread second(run, 0x22);
    first.join();
    second.join();
}
