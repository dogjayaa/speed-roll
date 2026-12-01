// Exercise the production hook handler and worker without installing a hook or
// sending any input to the desktop.
#define WINVER 0x0601
#define _WIN32_WINNT 0x0601
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#define UNICODE
#include <windows.h>
#include <atomic>
#include <cassert>

static HWND testForeground();
static SHORT testKey(int);
static UINT testSend(UINT, INPUT*, int);
#define GetForegroundWindow testForeground
#define GetAsyncKeyState testKey
#define SendInput testSend
#include "../main.cpp"
#undef SendInput
#undef GetAsyncKeyState
#undef GetForegroundWindow

enum class AfterFirst { none, focus, ctrl, alt, cancel };
static AfterFirst change;
static std::atomic<int> key{0}, sent{0};
static std::atomic<bool> switched{false};
static HANDLE first;

static HWND testForeground() {
    return reinterpret_cast<HWND>(switched.load() ? 2 : 1);
}
static SHORT testKey(int vk) {
    return key.load() == vk ? static_cast<SHORT>(0x8000) : 0;
}
static UINT testSend(UINT count, INPUT* input, int) {
    assert(input->type == INPUT_MOUSE && input->mi.dwExtraInfo == kInjectedTag);
    if (sent.fetch_add(1) == 0) {
        if (change == AfterFirst::focus) switched = true;
        if (change == AfterFirst::ctrl) key = VK_CONTROL;
        if (change == AfterFirst::alt) key = VK_MENU;
        if (change == AfterFirst::cancel) CancelQueuedWheel();
        SetEvent(first);
    }
    return count;
}

static void checkWorker(AfterFirst after, int expected, bool protect = true) {
    change = after;
    switched = false;
    key = 0;
    sent = 0;
    g_currentForegroundWindow = testForeground();
    g_config.preventZoomOverrun = protect;
    g_stopInjection = false;
    g_injectThread = CreateThread(nullptr, 0, InjectionThreadProc, nullptr, 0, nullptr);
    assert(g_injectThread);
    assert(QueueInjection(INJECT_WHEEL, 5));
    assert(WaitForSingleObject(first, 2000) == WAIT_OBJECT_0);
    for (int i = 0; i < 100 && sent.load() < expected; ++i) Sleep(10);
    Sleep(80);
    g_stopInjection = true;
    SetEvent(g_injectEvent);
    assert(WaitForSingleObject(g_injectThread, 2000) == WAIT_OBJECT_0);
    CloseHandle(g_injectThread);
    g_injectThread = nullptr;
    assert(sent.load() == expected);
}

static void checkHookDecisions() {
    // No consumer is running: inspect exactly what the handler would enqueue.
    g_injectThread = GetCurrentThread();
    g_currentForegroundWindow = testForeground();
    MSLLHOOKSTRUCT event{};
    event.mouseData = MAKELONG(0, 30);
    g_config.horizontalMultiplier = 0.5;
    HandleXButtonDown(false);
    for (int i = 0; i < 8; ++i) assert(HandleWheel(event));
    assert(g_injectHead.load() == 1);
    assert(g_injectQueue[0].action == INJECT_HWHEEL && g_injectQueue[0].data == -1);
    assert(HandleXButtonUp(false));
    assert(g_injectHead.load() == 1);  // no accidental back click
    g_vertical.direction = 1;
    g_vertical.fastDistance = 360;
    g_vertical.lastMs = NowMilliseconds() - 1;
    g_config.maxMultiplier = 16;
    assert(!HandleWheel(event));       // native quarter notch is never swallowed
    assert(g_injectHead.load() == 2 && g_injectQueue[1].action == INJECT_WHEEL);
    auto previous = g_injectQueue[1];
    key = VK_CONTROL;
    assert(!HandleWheel(event));
    key = 0;
    assert(!CanDeliverWheel(previous));
    g_injectTail.store(g_injectHead.load());
    g_injectThread = nullptr;
}

int main() {
    assert(QueryPerformanceFrequency(&g_qpcFrequency));
    // Equal speed, equal physical distance after warm-up, different packet sizes.
    for (int delta : {30, 120, 240, -30, -120, -240}) {
        wheel::Vertical v;
        double now = 0;
        const double step = std::abs(delta) / 120.0 * 50;
        auto tick = [&] { return v.advance(delta, now += step, 100, 3, 5, 1); };
        assert(tick().newStream);
        while (v.fastDistance < 360) tick();
        const double carry = v.extra.remainder;
        int extra = 0;
        for (int n = 0; n < 480 / std::abs(delta); ++n) extra += tick().notches;
        assert(extra == (delta > 0 ? 8 : -8) && carry == v.extra.remainder);
        assert(v.advance(-delta, now + step, 100, 3, 5, 1).newStream);
        assert(v.advance(-delta, now + 5000, 100, 3, 5, 1).notches == 0);
    }
    wheel::Vertical v;
    for (int i = 0; i < 4; ++i)
        assert(v.advance(120, i * 50, 100, 3, 5, 1).notches == (i == 3 ? 2 : 0));
    for (int i = 0; i < 8; ++i)
        assert(v.advance(120, 200 + i * 50, 100, 3, 1, 1).notches == 0);
    for (double multiplier : {0.1, 0.5, 1.0, 1.5}) {
        wheel::Distance distance;
        int total = 0;
        for (int i = 0; i < 40; ++i) total += distance.take(-30 * multiplier);
        assert(total == -static_cast<int>(10 * multiplier));
    }
    for (std::uint64_t now : {2592000000ULL, 4294967294ULL, 8640000000ULL}) {
        assert(wheel::waitMs(now, 0) == 0 && wheel::waitMs(now, now + 5) == 5);
        assert(wheel::waitMs(now + 6, now + 5) == 0);
    }
    first = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    g_injectEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    assert(first && g_injectEvent);
    checkHookDecisions();
    checkWorker(AfterFirst::none, 5);
    checkWorker(AfterFirst::focus, 1);
    checkWorker(AfterFirst::ctrl, 1);
    checkWorker(AfterFirst::alt, 1);
    checkWorker(AfterFirst::cancel, 1);
    checkWorker(AfterFirst::ctrl, 5, false);
    CloseHandle(g_injectEvent);
    CloseHandle(first);
    std::puts("PASS: vertical distance, slow/reverse, horizontal fractions, uptime, worker cancellation");
}
