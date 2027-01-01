#pragma once

#include <windows.h>
#include <atomic>
#include <cstddef>
#include <cstdint>

namespace radiofilter {

struct Settings {
    std::atomic<bool> enabled{true};
    std::atomic<bool> blockCommercials{true};
    std::atomic<bool> blockDjBanter{true};
    std::atomic<bool> blockNews{true};
    std::atomic<bool> blockWeather{false};
    std::atomic<bool> blockStationIds{false};
    std::atomic<bool> pureMusicMode{false};
    std::atomic<bool> autoSkipCurrent{true};
};

struct LiveStats {
    bool hooksInstalled = false;
    uint64_t totalCandidateChecks = 0;
    uint64_t blockedCandidates = 0;
    uint64_t forcedAdvertsBlocked = 0;
    uint64_t chooseRedirects = 0;
    uint64_t autoSkips = 0;
};

extern Settings g_settings;

void InitPaths(HMODULE mod);
bool LoadConfig();
bool SaveConfig();
void ResetDefaults();

bool InstallHooks(HMODULE mod);
void RemoveHooks();

// Checks if the player's currently playing radio track belongs to a blocked category.
// Safe to call from the script thread.
bool IsCurrentStationPlayingBlockedTrack(uint32_t stationHash, uint32_t* outCatHash = nullptr);

// Diagnostic helpers (script thread)
void InspectCurrentStation(uint32_t stationHash, char* outSummary, size_t outSummaryCap);
int DumpAllRadioCategoriesToLog();

LiveStats GetLiveStats();
void RecordAutoSkip();
const char* KnownCategoryName(uint32_t hash);

void LogInfo(const char* fmt, ...);

} // namespace radiofilter
