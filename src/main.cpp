// RadioFilter.asi - Cut radio commercials, DJ banter, news, weather & station IDs via engine scheduler hooks

#include "radio_filter.h"
#include "main.h"
#include "natives.h"

#include <cstdio>

namespace {

HMODULE g_module = nullptr;
int g_menuPage = 0;
bool g_syncingMenu = false;

int g_itemEnabled          = -1;
int g_itemBlockCommercials = -1;
int g_itemBlockDjBanter    = -1;
int g_itemBlockNews        = -1;
int g_itemBlockWeather     = -1;
int g_itemBlockStationIds  = -1;
int g_itemPureMusicMode    = -1;
int g_itemAutoSkipCurrent  = -1;

// Auto-skip guard state (script thread only)
uint32_t g_lastStationHash = 0u;
DWORD g_lastSkipTick = 0u;
int g_consecutiveSkips = 0;
bool g_skipRequestedNow = false;

void SyncMenuValues() {
    g_syncingMenu = true;
    if (g_menuPage > 0) {
        menuItemSet(g_menuPage, g_itemEnabled,          radiofilter::g_settings.enabled.load(std::memory_order_relaxed) ? 1 : 0);
        menuItemSet(g_menuPage, g_itemBlockCommercials, radiofilter::g_settings.blockCommercials.load(std::memory_order_relaxed) ? 1 : 0);
        menuItemSet(g_menuPage, g_itemBlockDjBanter,    radiofilter::g_settings.blockDjBanter.load(std::memory_order_relaxed) ? 1 : 0);
        menuItemSet(g_menuPage, g_itemBlockNews,        radiofilter::g_settings.blockNews.load(std::memory_order_relaxed) ? 1 : 0);
        menuItemSet(g_menuPage, g_itemBlockWeather,     radiofilter::g_settings.blockWeather.load(std::memory_order_relaxed) ? 1 : 0);
        menuItemSet(g_menuPage, g_itemBlockStationIds,  radiofilter::g_settings.blockStationIds.load(std::memory_order_relaxed) ? 1 : 0);
        menuItemSet(g_menuPage, g_itemPureMusicMode,    radiofilter::g_settings.pureMusicMode.load(std::memory_order_relaxed) ? 1 : 0);
        menuItemSet(g_menuPage, g_itemAutoSkipCurrent,  radiofilter::g_settings.autoSkipCurrent.load(std::memory_order_relaxed) ? 1 : 0);
    }
    g_syncingMenu = false;
}

void OnToggleBool(int, int, int value, void* ctx) {
    if (g_syncingMenu || !ctx) return;
    auto* target = static_cast<std::atomic<bool>*>(ctx);
    target->store(value != 0, std::memory_order_relaxed);
    radiofilter::SaveConfig();
    // Reset consecutive skip budget so turning a filter ON immediately skips a currently playing blocked track
    g_consecutiveSkips = 0;
}

void OnActionSkipNow(int, int, int, void*) {
    g_skipRequestedNow = true;
}

void OnActionInspect(int, int, int, void*) {
    const uint32_t stHash = radioStationNow();
    char summary[256] = {};
    radiofilter::InspectCurrentStation(stHash, summary, sizeof(summary));
    showNotification(summary);
}

void OnActionDumpCategories(int, int, int, void*) {
    const int count = radiofilter::DumpAllRadioCategoriesToLog();
    char msg[128] = {};
    snprintf(msg, sizeof(msg), "RadioFilter: Dumped %d categories to ViceHook.log", count);
    showNotification(msg);
}

void OnActionResetDefaults(int, int, int, void*) {
    radiofilter::ResetDefaults();
    SyncMenuValues();
    g_consecutiveSkips = 0;
    showNotification("RadioFilter: Reset to defaults");
}

int AddToggle(int page, const char* label, std::atomic<bool>* target) {
    VhMenuItem it = {};
    it.size = sizeof(VhMenuItem);
    it.kind = VH_ITEM_TOGGLE;
    it.label = label;
    it.value = target->load(std::memory_order_relaxed) ? 1 : 0;
    it.callback = &OnToggleBool;
    it.ctx = target;
    return menuItemAdd(page, &it);
}

int AddAction(int page, const char* label, VhMenuCallback cb) {
    VhMenuItem it = {};
    it.size = sizeof(VhMenuItem);
    it.kind = VH_ITEM_ACTION;
    it.label = label;
    it.callback = cb;
    return menuItemAdd(page, &it);
}

void BuildViceMenu() {
    g_menuPage = menuPageAdd(g_module, "Radio Filter");
    if (g_menuPage <= 0) {
        radiofilter::LogInfo("WARNING: menuPageAdd failed");
        return;
    }

    g_itemEnabled          = AddToggle(g_menuPage, "Enabled", &radiofilter::g_settings.enabled);
    g_itemBlockCommercials = AddToggle(g_menuPage, "Block Commercials", &radiofilter::g_settings.blockCommercials);
    g_itemBlockDjBanter    = AddToggle(g_menuPage, "Block DJ Banter", &radiofilter::g_settings.blockDjBanter);
    g_itemBlockNews        = AddToggle(g_menuPage, "Block News", &radiofilter::g_settings.blockNews);
    g_itemBlockWeather     = AddToggle(g_menuPage, "Block Weather", &radiofilter::g_settings.blockWeather);
    g_itemBlockStationIds  = AddToggle(g_menuPage, "Block Station IDs / Jingles", &radiofilter::g_settings.blockStationIds);
    g_itemPureMusicMode    = AddToggle(g_menuPage, "Pure Music Mode (Music Only)", &radiofilter::g_settings.pureMusicMode);
    g_itemAutoSkipCurrent  = AddToggle(g_menuPage, "Auto-Skip Current Blocked Track", &radiofilter::g_settings.autoSkipCurrent);
    AddAction(g_menuPage, "Skip Current Track Now", &OnActionSkipNow);
    AddAction(g_menuPage, "Inspect Current Station & Track", &OnActionInspect);
    AddAction(g_menuPage, "Dump All Radio Categories to Log", &OnActionDumpCategories);
    AddAction(g_menuPage, "Reset Defaults", &OnActionResetDefaults);
}

void TickAutoSkip(DWORD now) {
    if (g_skipRequestedNow) {
        g_skipRequestedNow = false;
        if (AUDIO::DOES_PLAYER_VEH_HAVE_RADIO()) {
            AUDIO::SKIP_RADIO_FORWARD();
            showNotification("RadioFilter: Skipped track forward");
        } else {
            showNotification("RadioFilter: Enter a vehicle with a radio first");
        }
        return;
    }

    if (!radiofilter::g_settings.enabled.load(std::memory_order_relaxed) ||
        !radiofilter::g_settings.autoSkipCurrent.load(std::memory_order_relaxed)) {
        return;
    }

    if (!AUDIO::DOES_PLAYER_VEH_HAVE_RADIO() || AUDIO::IS_RADIO_RETUNING()) {
        return;
    }

    const uint32_t stHash = radioStationNow();
    if (stHash == 0u) {
        g_lastStationHash = 0u;
        g_consecutiveSkips = 0;
        return;
    }

    if (stHash != g_lastStationHash) {
        g_lastStationHash = stHash;
        g_consecutiveSkips = 0;
    }

    uint32_t catHash = 0u;
    if (radiofilter::IsCurrentStationPlayingBlockedTrack(stHash, &catHash)) {
        if (g_consecutiveSkips < 5 && (now - g_lastSkipTick) >= 1500u) {
            g_lastSkipTick = now;
            ++g_consecutiveSkips;
            radiofilter::RecordAutoSkip();
            radiofilter::LogInfo("Auto-skipping blocked track on station 0x%08X (cat=0x%08X %s, attempt=%d)",
                                 stHash, catHash, radiofilter::KnownCategoryName(catHash), g_consecutiveSkips);
            AUDIO::SKIP_RADIO_FORWARD();
        }
    } else {
        g_consecutiveSkips = 0;
    }
}

void OnUnload() {
    radiofilter::RemoveHooks();
}

void ScriptMain() {
    radiofilter::LogInfo("ScriptMain started");
    radiofilter::InstallHooks(g_module);
    BuildViceMenu();

    DWORD lastPollTick = 0u;
    while (true) {
        const DWORD now = GetTickCount();
        if (g_skipRequestedNow || (now - lastPollTick) >= 250u) {
            lastPollTick = now;
            TickAutoSkip(now);
        }
        WAIT(0);
    }
}

} // namespace

extern "C" __declspec(dllexport) void ViceHookOnLoad() {
    radiofilter::InitPaths(g_module);
    radiofilter::LoadConfig();
    radiofilter::InstallHooks(g_module);
}

BOOL APIENTRY DllMain(HMODULE hModule, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        g_module = hModule;
        DisableThreadLibraryCalls(hModule);
        radiofilter::InitPaths(hModule);
        radiofilter::LoadConfig();
        unloadHandlerRegister(hModule, &OnUnload);
        scriptRegister(hModule, &ScriptMain);
    } else if (reason == DLL_PROCESS_DETACH) {
        radiofilter::RemoveHooks();
        scriptUnregister(hModule);
    }
    return TRUE;
}
