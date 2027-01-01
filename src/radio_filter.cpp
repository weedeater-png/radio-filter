#include "radio_filter.h"
#include "main.h"

#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <set>
#include <string>
#include <vector>

namespace radiofilter {

Settings g_settings;

namespace {

// ---------------------------------------------------------------------------
// Verified GTA VI (Xbox Series 1.0.2.1, preferred base 0x140000000) Radio RVAs
// ---------------------------------------------------------------------------
constexpr uint64_t kRvaRadioManagerPtr        = 0x0AB5CDF8ULL; // void* g_RadioManager
constexpr uint64_t kRvaCanStationPlayCategory = 0x001CB9C0ULL; // uint8_t (*)(void* station, void* metaRef)
constexpr uint64_t kRvaChooseNextCategory     = 0x001CB250ULL; // void*   (*)(void* station)
constexpr uint64_t kRvaGetNewsCategory        = 0x05086410ULL; // void*   (*)()
constexpr uint64_t kRvaGetMetaMgr             = 0x04DDB100ULL; // void*   (*)(int type)
constexpr uint64_t kRvaGetAudioObj            = 0x04E7E0F0ULL; // void*   (*)(void* metaMgr, uint32_t hash, int objType)
constexpr uint64_t kRvaFindStationByHash      = 0x009C9040ULL; // void*   (*)(void* radioMgr, uint32_t stationHash)
constexpr uint64_t kRvaStationGetCurSlot      = 0x00074630ULL; // void*   (*)(void* station)

// Exact 20-byte prologues verified unique (count=1) in game_scarlett_master.exe
constexpr uint8_t kPrologueCanStationPlayCategory[20] = {
    0x56, 0x57, 0x53, 0x48, 0x83, 0xEC, 0x30, 0x48,
    0x89, 0xCF, 0x48, 0x89, 0xD3, 0x48, 0x8B, 0x0A,
    0x48, 0x8B, 0x52, 0x08
};

constexpr uint8_t kPrologueChooseNextCategory[20] = {
    0x41, 0x57, 0x41, 0x56, 0x56, 0x57, 0x55, 0x53,
    0x48, 0x83, 0xEC, 0x48, 0x48, 0x8B, 0x81, 0x68,
    0x03, 0x00, 0x00, 0x48
};

// Verified struct offsets
constexpr size_t kMgrStationsOff        = 0x040; // void* stations[256]
constexpr size_t kMgrNumStationsOff     = 0x840; // int32_t numStations
constexpr size_t kMgrGlobalCatTblOff    = 0x860; // Bucket**
constexpr size_t kMgrGlobalCatCountOff  = 0x868; // uint32_t

constexpr size_t kStationForcedCatOff   = 0x368; // RadioTrackCategory*
constexpr size_t kStationCatTblOff      = 0x3B8; // Bucket**
constexpr size_t kStationCatCountOff    = 0x3C0; // uint32_t
constexpr size_t kStationForceAdvertOff = 0x651; // uint8_t

constexpr size_t kCatHashOff            = 0x008; // uint32_t joaat hash inside RadioTrackCategory (type 0x1C)
constexpr size_t kSlotCategoryOff       = 0x2F0; // RadioTrackCategory* inside audRadioSlot

constexpr uint32_t JoaatConst(const char* s) {
    uint32_t h = 0;
    while (*s) {
        unsigned char c = static_cast<unsigned char>(*s++);
        if (c >= 'A' && c <= 'Z') c = static_cast<unsigned char>(c - 'A' + 'a');
        h += c;
        h += (h << 10);
        h ^= (h >> 6);
    }
    h += (h << 3);
    h ^= (h >> 11);
    h += (h << 15);
    return h;
}

// Verified exact hashes from game_scarlett_master.exe disassembly
constexpr uint32_t kHashMusic          = 0x2BE42A81u; // radio_track_category_music
constexpr uint32_t kHashAdvert         = 0x949F37D0u; // radio_track_category_advert
constexpr uint32_t kHashDjBanter       = 0x68DCF72Cu; // radio_track_category_dj_banter
constexpr uint32_t kHashMusicBed       = 0xE6C6CA55u; // radio_track_category_music_bed

// Additional category hashes (computed via exact radio_track_category_* convention)
constexpr uint32_t kHashAdverts        = JoaatConst("radio_track_category_adverts");
constexpr uint32_t kHashToAdvert       = JoaatConst("radio_track_category_to_advert");
constexpr uint32_t kHashToAdverts      = JoaatConst("radio_track_category_to_adverts");
constexpr uint32_t kHashToAd           = JoaatConst("radio_track_category_to_ad");
constexpr uint32_t kHashToAds          = JoaatConst("radio_track_category_to_ads");
constexpr uint32_t kHashFromAdvert     = JoaatConst("radio_track_category_from_advert");
constexpr uint32_t kHashFromAd         = JoaatConst("radio_track_category_from_ad");
constexpr uint32_t kHashAdvertIntro    = JoaatConst("radio_track_category_advert_intro");
constexpr uint32_t kHashAdvertOutro    = JoaatConst("radio_track_category_advert_outro");
constexpr uint32_t kHashAdIntro        = JoaatConst("radio_track_category_ad_intro");
constexpr uint32_t kHashAdOutro        = JoaatConst("radio_track_category_ad_outro");
constexpr uint32_t kHashCommercial     = JoaatConst("radio_track_category_commercial");
constexpr uint32_t kHashCommercials    = JoaatConst("radio_track_category_commercials");

constexpr uint32_t kHashDjSolo         = JoaatConst("radio_track_category_dj_solo");
constexpr uint32_t kHashDj             = JoaatConst("radio_track_category_dj");
constexpr uint32_t kHashDjTalk         = JoaatConst("radio_track_category_dj_talk");
constexpr uint32_t kHashDjIntro        = JoaatConst("radio_track_category_dj_intro");
constexpr uint32_t kHashDjOutro        = JoaatConst("radio_track_category_dj_outro");
constexpr uint32_t kHashDjChatter      = JoaatConst("radio_track_category_dj_chatter");
constexpr uint32_t kHashMonoSolo       = JoaatConst("radio_track_category_mono_solo");
constexpr uint32_t kHashBanter         = JoaatConst("radio_track_category_banter");
constexpr uint32_t kHashCaller         = JoaatConst("radio_track_category_caller");
constexpr uint32_t kHashCallers        = JoaatConst("radio_track_category_callers");
constexpr uint32_t kHashTime           = JoaatConst("radio_track_category_time");
constexpr uint32_t kHashTimeOfDay      = JoaatConst("radio_track_category_time_of_day");
constexpr uint32_t kHashMorning        = JoaatConst("radio_track_category_morning");
constexpr uint32_t kHashAfternoon      = JoaatConst("radio_track_category_afternoon");
constexpr uint32_t kHashEvening        = JoaatConst("radio_track_category_evening");
constexpr uint32_t kHashNight          = JoaatConst("radio_track_category_night");

constexpr uint32_t kHashNews           = JoaatConst("radio_track_category_news");
constexpr uint32_t kHashToNews         = JoaatConst("radio_track_category_to_news");
constexpr uint32_t kHashFromNews       = JoaatConst("radio_track_category_from_news");
constexpr uint32_t kHashNewsIntro      = JoaatConst("radio_track_category_news_intro");
constexpr uint32_t kHashNewsOutro      = JoaatConst("radio_track_category_news_outro");
constexpr uint32_t kHashNewsStory      = JoaatConst("radio_track_category_news_story");
constexpr uint32_t kHashMissionNews    = JoaatConst("radio_track_category_mission_news");
constexpr uint32_t kHashBreakingNews   = JoaatConst("radio_track_category_breaking_news");
constexpr uint32_t kHashNewsBulletin   = JoaatConst("radio_track_category_news_bulletin");
constexpr uint32_t kHashNewsReport     = JoaatConst("radio_track_category_news_report");
constexpr uint32_t kHashTraffic        = JoaatConst("radio_track_category_traffic");

constexpr uint32_t kHashWeather        = JoaatConst("radio_track_category_weather");
constexpr uint32_t kHashToWeather      = JoaatConst("radio_track_category_to_weather");
constexpr uint32_t kHashFromWeather    = JoaatConst("radio_track_category_from_weather");
constexpr uint32_t kHashWeatherIntro   = JoaatConst("radio_track_category_weather_intro");
constexpr uint32_t kHashWeatherReport  = JoaatConst("radio_track_category_weather_report");

constexpr uint32_t kHashIdent          = JoaatConst("radio_track_category_ident");
constexpr uint32_t kHashIdents         = JoaatConst("radio_track_category_idents");
constexpr uint32_t kHashId             = JoaatConst("radio_track_category_id");
constexpr uint32_t kHashStationId      = JoaatConst("radio_track_category_station_id");
constexpr uint32_t kHashStationIdent   = JoaatConst("radio_track_category_station_ident");
constexpr uint32_t kHashJingle         = JoaatConst("radio_track_category_jingle");
constexpr uint32_t kHashPromo          = JoaatConst("radio_track_category_promo");
constexpr uint32_t kHashSting          = JoaatConst("radio_track_category_sting");
constexpr uint32_t kHashBumper         = JoaatConst("radio_track_category_bumper");

constexpr uint32_t kHashTalk           = JoaatConst("radio_track_category_talk");
constexpr uint32_t kHashTalkShow       = JoaatConst("radio_track_category_talk_show");
constexpr uint32_t kHashShow           = JoaatConst("radio_track_category_show");
constexpr uint32_t kHashSegment        = JoaatConst("radio_track_category_segment");
constexpr uint32_t kHashPodcast        = JoaatConst("radio_track_category_podcast");
constexpr uint32_t kHashInterview      = JoaatConst("radio_track_category_interview");

using FnCanStationPlayCategory = uint8_t (*)(void* station, void* metaRef);
using FnChooseNextCategory     = void*   (*)(void* station);
using FnGetNewsCategory        = void*   (*)();
using FnGetMetaMgr             = void*   (*)(int type);
using FnGetAudioObj            = void*   (*)(void* metaMgr, uint32_t hash, int objType);
using FnFindStationByHash      = void*   (*)(void* radioMgr, uint32_t stationHash);
using FnStationGetCurSlot      = void*   (*)(void* station);

struct HashNode {
    uint32_t key;
    uint32_t pad;
    void* value;
    HashNode* next;
};

uintptr_t g_gameBase = 0;

FnCanStationPlayCategory g_origCanPlay   = nullptr;
FnChooseNextCategory     g_origChooseCat = nullptr;
FnGetNewsCategory        g_fnGetNewsCat  = nullptr;
FnGetMetaMgr             g_fnGetMetaMgr  = nullptr;
FnGetAudioObj            g_fnGetAudioObj = nullptr;
FnFindStationByHash      g_fnFindStation = nullptr;
FnStationGetCurSlot      g_fnGetCurSlot  = nullptr;

int g_hookCanPlayId   = 0;
int g_hookChooseCatId = 0;

std::atomic<bool> g_hooksActive{false};
std::atomic<int> g_inFlight{0};

struct ScopedInFlight {
    ScopedInFlight() { g_inFlight.fetch_add(1, std::memory_order_acq_rel); }
    ~ScopedInFlight() { g_inFlight.fetch_sub(1, std::memory_order_acq_rel); }
};
std::atomic<uint64_t> g_totalCandidateChecks{0};
std::atomic<uint64_t> g_blockedCandidates{0};
std::atomic<uint64_t> g_forcedAdvertsBlocked{0};
std::atomic<uint64_t> g_chooseRedirects{0};
std::atomic<uint64_t> g_autoSkips{0};

// Lock-free cache of seen category hashes (for diagnostics)
constexpr size_t kMaxSeenHashes = 64;
std::atomic<uint32_t> g_seenHashes[kMaxSeenHashes];
std::atomic<void*> g_cachedMusicCat{nullptr};
std::atomic<uint32_t> g_cachedNewsHash{0};

std::string g_iniPath;

bool IsReadablePtr(const void* p) {
    const uintptr_t addr = reinterpret_cast<uintptr_t>(p);
    return addr >= 0x10000ULL && addr < 0x00007FFFFFFFFFFFULL;
}

void RecordSeenHash(uint32_t hash) {
    if (hash == 0u) return;
    for (size_t i = 0; i < kMaxSeenHashes; ++i) {
        uint32_t cur = g_seenHashes[i].load(std::memory_order_relaxed);
        if (cur == hash) return;
        if (cur == 0u) {
            uint32_t expected = 0u;
            if (g_seenHashes[i].compare_exchange_strong(expected, hash, std::memory_order_relaxed)) {
                return;
            }
            if (expected == hash) return;
        }
    }
}

void* GetMusicCategoryObj() {
    void* cached = g_cachedMusicCat.load(std::memory_order_acquire);
    if (IsReadablePtr(cached)) return cached;
    if (!g_fnGetMetaMgr || !g_fnGetAudioObj) return nullptr;
    void* mgr = g_fnGetMetaMgr(2);
    if (!IsReadablePtr(mgr)) return nullptr;
    void* obj = g_fnGetAudioObj(mgr, kHashMusic, 0x1C);
    if (IsReadablePtr(obj)) {
        g_cachedMusicCat.store(obj, std::memory_order_release);
    }
    return obj;
}

void* GetRuntimeNewsCategoryObj() {
    if (!g_fnGetNewsCat) return nullptr;
    void* obj = g_fnGetNewsCat();
    if (IsReadablePtr(obj)) {
        const uint32_t h = *reinterpret_cast<const uint32_t*>(static_cast<const uint8_t*>(obj) + kCatHashOff);
        if (h != 0u) {
            g_cachedNewsHash.store(h, std::memory_order_relaxed);
        }
    }
    return obj;
}

bool HashTableContains(const void* bucketsPtr, uint32_t bucketCount, uint32_t targetHash) {
    if (!IsReadablePtr(bucketsPtr) || bucketCount == 0u || bucketCount > 4096u) return false;
    const auto* buckets = static_cast<HashNode* const*>(bucketsPtr);
    const HashNode* node = buckets[targetHash % bucketCount];
    int safety = 0;
    while (IsReadablePtr(node) && safety < 64) {
        if (node->key == targetHash) return true;
        node = node->next;
        ++safety;
    }
    return false;
}

bool StationHasCategoryHash(const void* station, uint32_t targetHash) {
    if (!IsReadablePtr(station)) return false;
    const auto* sb = static_cast<const uint8_t*>(station);
    const void* buckets = *reinterpret_cast<void* const*>(sb + kStationCatTblOff);
    const uint32_t count = *reinterpret_cast<const uint32_t*>(sb + kStationCatCountOff);
    return HashTableContains(buckets, count, targetHash);
}

bool IsCommercialHash(uint32_t h) {
    switch (h) {
        case kHashAdvert:
        case kHashAdverts:
        case kHashToAdvert:
        case kHashToAdverts:
        case kHashToAd:
        case kHashToAds:
        case kHashFromAdvert:
        case kHashFromAd:
        case kHashAdvertIntro:
        case kHashAdvertOutro:
        case kHashAdIntro:
        case kHashAdOutro:
        case kHashCommercial:
        case kHashCommercials:
            return true;
        default:
            return false;
    }
}

bool IsDjBanterHash(uint32_t h) {
    switch (h) {
        case kHashDjBanter:
        case kHashMusicBed:
        case kHashDjSolo:
        case kHashDj:
        case kHashDjTalk:
        case kHashDjIntro:
        case kHashDjOutro:
        case kHashDjChatter:
        case kHashMonoSolo:
        case kHashBanter:
        case kHashCaller:
        case kHashCallers:
        case kHashTime:
        case kHashTimeOfDay:
        case kHashMorning:
        case kHashAfternoon:
        case kHashEvening:
        case kHashNight:
            return true;
        default:
            return false;
    }
}

bool IsNewsHash(uint32_t h, const void* catPtr) {
    if (catPtr) {
        void* newsObj = GetRuntimeNewsCategoryObj();
        if (newsObj && catPtr == newsObj) return true;
    }
    const uint32_t cachedNews = g_cachedNewsHash.load(std::memory_order_relaxed);
    if (cachedNews != 0u && h == cachedNews) return true;
    switch (h) {
        case kHashNews:
        case kHashToNews:
        case kHashFromNews:
        case kHashNewsIntro:
        case kHashNewsOutro:
        case kHashNewsStory:
        case kHashMissionNews:
        case kHashBreakingNews:
        case kHashNewsBulletin:
        case kHashNewsReport:
        case kHashTraffic:
            return true;
        default:
            return false;
    }
}

bool IsWeatherHash(uint32_t h) {
    switch (h) {
        case kHashWeather:
        case kHashToWeather:
        case kHashFromWeather:
        case kHashWeatherIntro:
        case kHashWeatherReport:
            return true;
        default:
            return false;
    }
}

bool IsStationIdHash(uint32_t h) {
    switch (h) {
        case kHashIdent:
        case kHashIdents:
        case kHashId:
        case kHashStationId:
        case kHashStationIdent:
        case kHashJingle:
        case kHashPromo:
        case kHashSting:
        case kHashBumper:
            return true;
        default:
            return false;
    }
}

bool MatchesActiveFilter(uint32_t catHash, const void* catPtr, bool stationHasMusic) {
    if (!g_settings.enabled.load(std::memory_order_relaxed)) return false;

    if (catHash == kHashMusic) {
        return false; // Never block music itself
    }

    if (g_settings.pureMusicMode.load(std::memory_order_relaxed)) {
        // Pure Music Mode blocks everything non-music ONLY on stations that actually have music
        if (stationHasMusic) return true;
    }

    if (g_settings.blockCommercials.load(std::memory_order_relaxed) && IsCommercialHash(catHash)) {
        return true;
    }
    if (g_settings.blockNews.load(std::memory_order_relaxed) && IsNewsHash(catHash, catPtr)) {
        return true;
    }
    if (g_settings.blockWeather.load(std::memory_order_relaxed) && IsWeatherHash(catHash)) {
        return true;
    }
    if (g_settings.blockStationIds.load(std::memory_order_relaxed) && IsStationIdHash(catHash)) {
        return true;
    }
    if (g_settings.blockDjBanter.load(std::memory_order_relaxed) && IsDjBanterHash(catHash)) {
        // Only block DJ banter on stations that have music or another non-banter category
        if (stationHasMusic) return true;
    }
    return false;
}

// Guard so a talk-only station with only 1 category doesn't block its sole category
bool StationHasAnyUnblockedCategory(const void* station, uint32_t excludingHash) {
    if (!IsReadablePtr(station)) return false;
    if (StationHasCategoryHash(station, kHashMusic) && excludingHash != kHashMusic) {
        return true;
    }
    const auto* sb = static_cast<const uint8_t*>(station);
    const void* bucketsPtr = *reinterpret_cast<void* const*>(sb + kStationCatTblOff);
    const uint32_t bucketCount = *reinterpret_cast<const uint32_t*>(sb + kStationCatCountOff);
    if (!IsReadablePtr(bucketsPtr) || bucketCount == 0u || bucketCount > 4096u) return false;

    const auto* buckets = static_cast<HashNode* const*>(bucketsPtr);
    for (uint32_t i = 0; i < bucketCount; ++i) {
        const HashNode* node = buckets[i];
        int safety = 0;
        while (IsReadablePtr(node) && safety < 64) {
            const uint32_t h = node->key;
            if (h != 0u && h != excludingHash && !MatchesActiveFilter(h, nullptr, false)) {
                return true;
            }
            node = node->next;
            ++safety;
        }
    }
    return false;
}

bool ShouldBlockCategoryForStation(const void* station, const void* catPtr, uint32_t catHash) {
    const bool hasMusic = StationHasCategoryHash(station, kHashMusic);
    if (!MatchesActiveFilter(catHash, catPtr, hasMusic)) return false;
    if (hasMusic) return true;
    // Non-music station (e.g. talk radio): only block if another allowed category exists
    return StationHasAnyUnblockedCategory(station, catHash);
}

// ---------------------------------------------------------------------------
// Detour #1: CanStationPlayCategory (0x1401CB9C0)
// ---------------------------------------------------------------------------
uint8_t HookCanStationPlayCategory(void* station, void* metaRef) {
    ScopedInFlight guard;
    const FnCanStationPlayCategory orig = g_origCanPlay;
    if (!orig) return 0;
    if (!g_hooksActive.load(std::memory_order_acquire)) {
        return orig(station, metaRef);
    }

    g_totalCandidateChecks.fetch_add(1, std::memory_order_relaxed);

    if (IsReadablePtr(metaRef)) {
        void* catPtr = *reinterpret_cast<void**>(metaRef);
        if (IsReadablePtr(catPtr)) {
            const uint32_t catHash = *reinterpret_cast<const uint32_t*>(
                static_cast<const uint8_t*>(catPtr) + kCatHashOff);
            RecordSeenHash(catHash);
            if (catHash == kHashMusic && !g_cachedMusicCat.load(std::memory_order_relaxed)) {
                g_cachedMusicCat.store(catPtr, std::memory_order_release);
            }

            if (ShouldBlockCategoryForStation(station, catPtr, catHash)) {
                g_blockedCandidates.fetch_add(1, std::memory_order_relaxed);
                return 0;
            }
        }
    }

    return orig(station, metaRef);
}

// ---------------------------------------------------------------------------
// Detour #2: ChooseNextCategory (0x1401CB250)
// ---------------------------------------------------------------------------
void* HookChooseNextCategory(void* station) {
    ScopedInFlight guard;
    const FnChooseNextCategory orig = g_origChooseCat;
    if (!orig) return nullptr;
    if (!g_hooksActive.load(std::memory_order_acquire)) {
        return orig(station);
    }

    if (IsReadablePtr(station) && g_settings.enabled.load(std::memory_order_relaxed)) {
        auto* sb = static_cast<uint8_t*>(station);

        // Guard direct forceAdvert bypass ([station + 0x651] == 1 -> returns advert directly)
        if (g_settings.blockCommercials.load(std::memory_order_relaxed) ||
            (g_settings.pureMusicMode.load(std::memory_order_relaxed) && StationHasCategoryHash(station, kHashMusic))) {
            if (sb[kStationForceAdvertOff] == 1) {
                sb[kStationForceAdvertOff] = 0;
                g_forcedAdvertsBlocked.fetch_add(1, std::memory_order_relaxed);
            }
        }

        // Guard forcedNextCategory ([station + 0x368]) if it points to a blocked category
        void* forcedCat = *reinterpret_cast<void**>(sb + kStationForcedCatOff);
        if (IsReadablePtr(forcedCat)) {
            const uint32_t fh = *reinterpret_cast<const uint32_t*>(
                static_cast<const uint8_t*>(forcedCat) + kCatHashOff);
            RecordSeenHash(fh);
            if (ShouldBlockCategoryForStation(station, forcedCat, fh)) {
                *reinterpret_cast<void**>(sb + kStationForcedCatOff) = nullptr;
                g_chooseRedirects.fetch_add(1, std::memory_order_relaxed);
            }
        }
    }

    void* chosen = orig(station);

    if (IsReadablePtr(chosen)) {
        const uint32_t catHash = *reinterpret_cast<const uint32_t*>(
            static_cast<const uint8_t*>(chosen) + kCatHashOff);
        RecordSeenHash(catHash);
        if (catHash == kHashMusic && !g_cachedMusicCat.load(std::memory_order_relaxed)) {
            g_cachedMusicCat.store(chosen, std::memory_order_release);
        }

        if (ShouldBlockCategoryForStation(station, chosen, catHash)) {
            void* musicObj = GetMusicCategoryObj();
            if (IsReadablePtr(musicObj) && StationHasCategoryHash(station, kHashMusic)) {
                g_chooseRedirects.fetch_add(1, std::memory_order_relaxed);
                return musicObj;
            }
        }
    }

    return chosen;
}

std::string Trim(const std::string& s) {
    size_t a = 0;
    while (a < s.size() && (s[a] == ' ' || s[a] == '\t' || s[a] == '\r' || s[a] == '\n')) ++a;
    size_t b = s.size();
    while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r' || s[b - 1] == '\n')) --b;
    return s.substr(a, b - a);
}

void* GetRadioManager() {
    if (!g_gameBase) return nullptr;
    void* mgr = *reinterpret_cast<void* const*>(g_gameBase + kRvaRadioManagerPtr);
    return IsReadablePtr(mgr) ? mgr : nullptr;
}

void CollectHashesFromTable(const void* bucketsPtr, uint32_t bucketCount, std::set<uint32_t>& out) {
    if (!IsReadablePtr(bucketsPtr) || bucketCount == 0u || bucketCount > 4096u) return;
    const auto* buckets = static_cast<HashNode* const*>(bucketsPtr);
    for (uint32_t i = 0; i < bucketCount; ++i) {
        const HashNode* node = buckets[i];
        int safety = 0;
        while (IsReadablePtr(node) && safety < 64) {
            if (node->key != 0u) out.insert(node->key);
            node = node->next;
            ++safety;
        }
    }
}

} // namespace

void LogInfo(const char* fmt, ...) {
    char buf[1024];
    va_list args;
    va_start(args, fmt);
    vsnprintf(buf, sizeof(buf), fmt, args);
    va_end(args);

    char prefixed[1100];
    snprintf(prefixed, sizeof(prefixed), "[RadioFilter] %s", buf);
    logLine(prefixed);
}

const char* KnownCategoryName(uint32_t hash) {
    if (hash == 0u) return "none";
    const uint32_t newsRuntime = g_cachedNewsHash.load(std::memory_order_relaxed);
    if (newsRuntime != 0u && hash == newsRuntime) return "radio_track_category_news (runtime)";
    switch (hash) {
        case kHashMusic:         return "radio_track_category_music";
        case kHashAdvert:        return "radio_track_category_advert";
        case kHashAdverts:       return "radio_track_category_adverts";
        case kHashToAdvert:      return "radio_track_category_to_advert";
        case kHashToAdverts:     return "radio_track_category_to_adverts";
        case kHashToAd:          return "radio_track_category_to_ad";
        case kHashToAds:         return "radio_track_category_to_ads";
        case kHashFromAdvert:    return "radio_track_category_from_advert";
        case kHashFromAd:        return "radio_track_category_from_ad";
        case kHashAdvertIntro:   return "radio_track_category_advert_intro";
        case kHashAdvertOutro:   return "radio_track_category_advert_outro";
        case kHashAdIntro:       return "radio_track_category_ad_intro";
        case kHashAdOutro:       return "radio_track_category_ad_outro";
        case kHashCommercial:    return "radio_track_category_commercial";
        case kHashCommercials:   return "radio_track_category_commercials";
        case kHashDjBanter:      return "radio_track_category_dj_banter";
        case kHashMusicBed:      return "radio_track_category_music_bed";
        case kHashDjSolo:        return "radio_track_category_dj_solo";
        case kHashDj:            return "radio_track_category_dj";
        case kHashDjTalk:        return "radio_track_category_dj_talk";
        case kHashDjIntro:       return "radio_track_category_dj_intro";
        case kHashDjOutro:       return "radio_track_category_dj_outro";
        case kHashDjChatter:     return "radio_track_category_dj_chatter";
        case kHashMonoSolo:      return "radio_track_category_mono_solo";
        case kHashBanter:        return "radio_track_category_banter";
        case kHashCaller:        return "radio_track_category_caller";
        case kHashCallers:       return "radio_track_category_callers";
        case kHashTime:          return "radio_track_category_time";
        case kHashTimeOfDay:     return "radio_track_category_time_of_day";
        case kHashMorning:       return "radio_track_category_morning";
        case kHashAfternoon:     return "radio_track_category_afternoon";
        case kHashEvening:       return "radio_track_category_evening";
        case kHashNight:         return "radio_track_category_night";
        case kHashNews:          return "radio_track_category_news";
        case kHashToNews:        return "radio_track_category_to_news";
        case kHashFromNews:      return "radio_track_category_from_news";
        case kHashNewsIntro:     return "radio_track_category_news_intro";
        case kHashNewsOutro:     return "radio_track_category_news_outro";
        case kHashNewsStory:     return "radio_track_category_news_story";
        case kHashMissionNews:   return "radio_track_category_mission_news";
        case kHashBreakingNews:  return "radio_track_category_breaking_news";
        case kHashNewsBulletin:  return "radio_track_category_news_bulletin";
        case kHashNewsReport:    return "radio_track_category_news_report";
        case kHashTraffic:       return "radio_track_category_traffic";
        case kHashWeather:       return "radio_track_category_weather";
        case kHashToWeather:     return "radio_track_category_to_weather";
        case kHashFromWeather:   return "radio_track_category_from_weather";
        case kHashWeatherIntro:  return "radio_track_category_weather_intro";
        case kHashWeatherReport: return "radio_track_category_weather_report";
        case kHashIdent:         return "radio_track_category_ident";
        case kHashIdents:        return "radio_track_category_idents";
        case kHashId:            return "radio_track_category_id";
        case kHashStationId:     return "radio_track_category_station_id";
        case kHashStationIdent:  return "radio_track_category_station_ident";
        case kHashJingle:        return "radio_track_category_jingle";
        case kHashPromo:         return "radio_track_category_promo";
        case kHashSting:         return "radio_track_category_sting";
        case kHashBumper:        return "radio_track_category_bumper";
        case kHashTalk:          return "radio_track_category_talk";
        case kHashTalkShow:      return "radio_track_category_talk_show";
        case kHashShow:          return "radio_track_category_show";
        case kHashSegment:       return "radio_track_category_segment";
        case kHashPodcast:       return "radio_track_category_podcast";
        case kHashInterview:     return "radio_track_category_interview";
        default:                 return "unknown";
    }
}

void InitPaths(HMODULE mod) {
    char pathBuf[MAX_PATH] = {};
    if (mod && GetModuleFileNameA(mod, pathBuf, MAX_PATH) > 0) {
        std::string p(pathBuf);
        const size_t dot = p.find_last_of('.');
        const size_t slash = p.find_last_of("\\/");
        if (dot != std::string::npos && (slash == std::string::npos || dot > slash)) {
            p = p.substr(0, dot);
        }
        g_iniPath = p + ".ini";
    } else {
        g_iniPath = "RadioFilter.ini";
    }
}

bool LoadConfig() {
    if (g_iniPath.empty()) return false;
    std::ifstream in(g_iniPath);
    if (!in.is_open()) {
        SaveConfig();
        return false;
    }

    std::string line;
    while (std::getline(in, line)) {
        line = Trim(line);
        if (line.empty() || line[0] == '#' || line[0] == ';' || line[0] == '[') continue;
        const size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        const std::string k = Trim(line.substr(0, eq));
        const std::string v = Trim(line.substr(eq + 1));
        if (v.empty()) continue;

        int val = 0;
        try {
            val = std::stoi(v);
        } catch (...) {
            continue;
        }

        if      (k == "enabled")           g_settings.enabled.store(val != 0, std::memory_order_relaxed);
        else if (k == "block_commercials") g_settings.blockCommercials.store(val != 0, std::memory_order_relaxed);
        else if (k == "block_dj_banter")   g_settings.blockDjBanter.store(val != 0, std::memory_order_relaxed);
        else if (k == "block_news")        g_settings.blockNews.store(val != 0, std::memory_order_relaxed);
        else if (k == "block_weather")     g_settings.blockWeather.store(val != 0, std::memory_order_relaxed);
        else if (k == "block_station_ids") g_settings.blockStationIds.store(val != 0, std::memory_order_relaxed);
        else if (k == "pure_music_mode")   g_settings.pureMusicMode.store(val != 0, std::memory_order_relaxed);
        else if (k == "auto_skip_current") g_settings.autoSkipCurrent.store(val != 0, std::memory_order_relaxed);
    }

    LogInfo("Loaded config from %s (En=%d Ads=%d DJ=%d News=%d Weather=%d IDs=%d PureMusic=%d AutoSkip=%d)",
            g_iniPath.c_str(),
            g_settings.enabled.load(std::memory_order_relaxed) ? 1 : 0,
            g_settings.blockCommercials.load(std::memory_order_relaxed) ? 1 : 0,
            g_settings.blockDjBanter.load(std::memory_order_relaxed) ? 1 : 0,
            g_settings.blockNews.load(std::memory_order_relaxed) ? 1 : 0,
            g_settings.blockWeather.load(std::memory_order_relaxed) ? 1 : 0,
            g_settings.blockStationIds.load(std::memory_order_relaxed) ? 1 : 0,
            g_settings.pureMusicMode.load(std::memory_order_relaxed) ? 1 : 0,
            g_settings.autoSkipCurrent.load(std::memory_order_relaxed) ? 1 : 0);
    return true;
}

bool SaveConfig() {
    if (g_iniPath.empty()) return false;
    std::ofstream out(g_iniPath, std::ios::trunc);
    if (!out.is_open()) return false;

    out << "# RadioFilter configuration (GTA VI 1.0.2.1)\n";
    out << "# 1 = enabled/blocked, 0 = disabled/allowed\n\n";
    out << "[RadioFilter]\n";
    out << "enabled = "           << (g_settings.enabled.load(std::memory_order_relaxed) ? 1 : 0) << "\n";
    out << "block_commercials = " << (g_settings.blockCommercials.load(std::memory_order_relaxed) ? 1 : 0) << "\n";
    out << "block_dj_banter = "   << (g_settings.blockDjBanter.load(std::memory_order_relaxed) ? 1 : 0) << "\n";
    out << "block_news = "        << (g_settings.blockNews.load(std::memory_order_relaxed) ? 1 : 0) << "\n";
    out << "block_weather = "     << (g_settings.blockWeather.load(std::memory_order_relaxed) ? 1 : 0) << "\n";
    out << "block_station_ids = " << (g_settings.blockStationIds.load(std::memory_order_relaxed) ? 1 : 0) << "\n";
    out << "pure_music_mode = "   << (g_settings.pureMusicMode.load(std::memory_order_relaxed) ? 1 : 0) << "\n";
    out << "auto_skip_current = " << (g_settings.autoSkipCurrent.load(std::memory_order_relaxed) ? 1 : 0) << "\n";
    return out.good();
}

void ResetDefaults() {
    g_settings.enabled.store(true, std::memory_order_relaxed);
    g_settings.blockCommercials.store(true, std::memory_order_relaxed);
    g_settings.blockDjBanter.store(true, std::memory_order_relaxed);
    g_settings.blockNews.store(true, std::memory_order_relaxed);
    g_settings.blockWeather.store(false, std::memory_order_relaxed);
    g_settings.blockStationIds.store(false, std::memory_order_relaxed);
    g_settings.pureMusicMode.store(false, std::memory_order_relaxed);
    g_settings.autoSkipCurrent.store(true, std::memory_order_relaxed);
    SaveConfig();
}

bool InstallHooks(HMODULE mod) {
    if (g_hooksActive.load(std::memory_order_acquire)) return true;

    void* basePtr = getGameBase();
    if (!basePtr) {
        LogInfo("ERROR: getGameBase() returned null");
        return false;
    }
    g_gameBase = reinterpret_cast<uintptr_t>(basePtr);

    g_fnGetNewsCat  = reinterpret_cast<FnGetNewsCategory>(g_gameBase + kRvaGetNewsCategory);
    g_fnGetMetaMgr  = reinterpret_cast<FnGetMetaMgr>(g_gameBase + kRvaGetMetaMgr);
    g_fnGetAudioObj = reinterpret_cast<FnGetAudioObj>(g_gameBase + kRvaGetAudioObj);
    g_fnFindStation = reinterpret_cast<FnFindStationByHash>(g_gameBase + kRvaFindStationByHash);
    g_fnGetCurSlot  = reinterpret_cast<FnStationGetCurSlot>(g_gameBase + kRvaStationGetCurSlot);

    void* targetCanPlay = reinterpret_cast<void*>(g_gameBase + kRvaCanStationPlayCategory);
    g_origCanPlay = nullptr;
    const int id1 = hookInstall(mod, targetCanPlay,
                                reinterpret_cast<void*>(&HookCanStationPlayCategory),
                                reinterpret_cast<void**>(&g_origCanPlay),
                                kPrologueCanStationPlayCategory,
                                static_cast<int>(sizeof(kPrologueCanStationPlayCategory)));
    if (id1 <= 0 || !g_origCanPlay) {
        LogInfo("ERROR: Failed to hook CanStationPlayCategory at 0x%p (id=%d)", targetCanPlay, id1);
        return false;
    }

    void* targetChoose = reinterpret_cast<void*>(g_gameBase + kRvaChooseNextCategory);
    g_origChooseCat = nullptr;
    const int id2 = hookInstall(mod, targetChoose,
                                reinterpret_cast<void*>(&HookChooseNextCategory),
                                reinterpret_cast<void**>(&g_origChooseCat),
                                kPrologueChooseNextCategory,
                                static_cast<int>(sizeof(kPrologueChooseNextCategory)));
    if (id2 <= 0 || !g_origChooseCat) {
        LogInfo("ERROR: Failed to hook ChooseNextCategory at 0x%p (id=%d)", targetChoose, id2);
        hookRemove(id1);
        return false;
    }

    g_hookCanPlayId   = id1;
    g_hookChooseCatId = id2;
    g_hooksActive.store(true, std::memory_order_release);

    LogInfo("Installed 2/2 radio scheduler hooks (CanPlay id=%d @ 0x%p, ChooseCat id=%d @ 0x%p)",
            id1, targetCanPlay, id2, targetChoose);
    return true;
}

void RemoveHooks() {
    if (!g_hooksActive.exchange(false, std::memory_order_acq_rel)) return;
    if (g_hookChooseCatId > 0) {
        hookRemove(g_hookChooseCatId);
        g_hookChooseCatId = 0;
    }
    if (g_hookCanPlayId > 0) {
        hookRemove(g_hookCanPlayId);
        g_hookCanPlayId = 0;
    }
    for (int i = 0; i < 50 && g_inFlight.load(std::memory_order_acquire) > 0; ++i) {
        Sleep(1);
    }
    g_cachedMusicCat.store(nullptr, std::memory_order_release);
    LogInfo("Removed RadioFilter hooks cleanly");
}

bool IsCurrentStationPlayingBlockedTrack(uint32_t stationHash, uint32_t* outCatHash) {
    if (outCatHash) *outCatHash = 0u;
    if (!g_hooksActive.load(std::memory_order_acquire) || stationHash == 0u) return false;
    if (!g_fnFindStation || !g_fnGetCurSlot) return false;

    void* mgr = GetRadioManager();
    if (!mgr) return false;

    void* station = g_fnFindStation(mgr, stationHash);
    if (!IsReadablePtr(station)) return false;

    void* slot = g_fnGetCurSlot(station);
    if (!IsReadablePtr(slot)) return false;

    void* catPtr = *reinterpret_cast<void* const*>(static_cast<const uint8_t*>(slot) + kSlotCategoryOff);
    if (!IsReadablePtr(catPtr)) return false;

    const uint32_t catHash = *reinterpret_cast<const uint32_t*>(static_cast<const uint8_t*>(catPtr) + kCatHashOff);
    if (outCatHash) *outCatHash = catHash;
    RecordSeenHash(catHash);

    return ShouldBlockCategoryForStation(station, catPtr, catHash);
}

void InspectCurrentStation(uint32_t stationHash, char* outSummary, size_t outSummaryCap) {
    const LiveStats st = GetLiveStats();
    uint32_t catHash = 0u;
    bool blockedNow = false;
    bool hasMusic = false;

    void* mgr = GetRadioManager();
    if (mgr && stationHash != 0u && g_fnFindStation && g_fnGetCurSlot) {
        void* station = g_fnFindStation(mgr, stationHash);
        if (IsReadablePtr(station)) {
            hasMusic = StationHasCategoryHash(station, kHashMusic);
            void* slot = g_fnGetCurSlot(station);
            if (IsReadablePtr(slot)) {
                void* catPtr = *reinterpret_cast<void* const*>(
                    static_cast<const uint8_t*>(slot) + kSlotCategoryOff);
                if (IsReadablePtr(catPtr)) {
                    catHash = *reinterpret_cast<const uint32_t*>(
                        static_cast<const uint8_t*>(catPtr) + kCatHashOff);
                    blockedNow = ShouldBlockCategoryForStation(station, catPtr, catHash);
                }
            }
        }
    }

    const char* catName = KnownCategoryName(catHash);
    LogInfo("Inspect: station=0x%08X hasMusic=%d curCat=0x%08X (%s) blockedNow=%d | hooks=%d checks=%llu blocked=%llu forceAds=%llu redirects=%llu autoSkips=%llu",
            stationHash, hasMusic ? 1 : 0, catHash, catName, blockedNow ? 1 : 0,
            st.hooksInstalled ? 1 : 0,
            static_cast<unsigned long long>(st.totalCandidateChecks),
            static_cast<unsigned long long>(st.blockedCandidates),
            static_cast<unsigned long long>(st.forcedAdvertsBlocked),
            static_cast<unsigned long long>(st.chooseRedirects),
            static_cast<unsigned long long>(st.autoSkips));

    if (outSummary && outSummaryCap > 0) {
        if (stationHash == 0u) {
            snprintf(outSummary, outSummaryCap,
                     "RadioFilter: Radio off | Blocked=%llu ForceAds=%llu Skips=%llu",
                     static_cast<unsigned long long>(st.blockedCandidates),
                     static_cast<unsigned long long>(st.forcedAdvertsBlocked),
                     static_cast<unsigned long long>(st.autoSkips));
        } else {
            snprintf(outSummary, outSummaryCap,
                     "Now: %s (0x%08X) | Blocked=%llu ForceAds=%llu Skips=%llu",
                     catName, catHash,
                     static_cast<unsigned long long>(st.blockedCandidates),
                     static_cast<unsigned long long>(st.forcedAdvertsBlocked),
                     static_cast<unsigned long long>(st.autoSkips));
        }
    }
}

int DumpAllRadioCategoriesToLog() {
    void* mgr = GetRadioManager();
    std::set<uint32_t> globalHashes;
    std::set<uint32_t> stationHashes;
    std::set<uint32_t> seenHashes;
    int numStations = 0;

    void* newsObj = GetRuntimeNewsCategoryObj();
    uint32_t newsHash = 0u;
    if (IsReadablePtr(newsObj)) {
        newsHash = *reinterpret_cast<const uint32_t*>(static_cast<const uint8_t*>(newsObj) + kCatHashOff);
    }

    if (mgr) {
        const auto* mb = static_cast<const uint8_t*>(mgr);
        const void* gBuckets = *reinterpret_cast<void* const*>(mb + kMgrGlobalCatTblOff);
        const uint32_t gCount = *reinterpret_cast<const uint32_t*>(mb + kMgrGlobalCatCountOff);
        CollectHashesFromTable(gBuckets, gCount, globalHashes);

        numStations = *reinterpret_cast<const int32_t*>(mb + kMgrNumStationsOff);
        const int clamped = std::clamp(numStations, 0, 256);
        const auto* stations = reinterpret_cast<void* const*>(mb + kMgrStationsOff);
        for (int i = 0; i < clamped; ++i) {
            void* st = stations[i];
            if (!IsReadablePtr(st)) continue;
            const auto* sb = static_cast<const uint8_t*>(st);
            const void* sBuckets = *reinterpret_cast<void* const*>(sb + kStationCatTblOff);
            const uint32_t sCount = *reinterpret_cast<const uint32_t*>(sb + kStationCatCountOff);
            CollectHashesFromTable(sBuckets, sCount, stationHashes);
        }
    }

    for (size_t i = 0; i < kMaxSeenHashes; ++i) {
        const uint32_t h = g_seenHashes[i].load(std::memory_order_relaxed);
        if (h != 0u) seenHashes.insert(h);
    }

    std::set<uint32_t> allHashes;
    allHashes.insert(globalHashes.begin(), globalHashes.end());
    allHashes.insert(stationHashes.begin(), stationHashes.end());
    allHashes.insert(seenHashes.begin(), seenHashes.end());
    if (newsHash != 0u) allHashes.insert(newsHash);

    LogInfo("=== DumpAllRadioCategoriesToLog: stations=%d global=%zu station=%zu seen=%zu totalUnique=%zu runtimeNews=0x%08X ===",
            numStations, globalHashes.size(), stationHashes.size(), seenHashes.size(), allHashes.size(), newsHash);

    for (uint32_t h : allHashes) {
        const char* name = KnownCategoryName(h);
        const bool inGlobal = globalHashes.count(h) > 0;
        const bool inStation = stationHashes.count(h) > 0;
        const bool inSeen = seenHashes.count(h) > 0;
        const bool blockedNow = MatchesActiveFilter(h, (h == newsHash) ? newsObj : nullptr, true);
        LogInfo("  cat 0x%08X  %-36s  [global=%d station=%d seen=%d]  blocked=%d",
                h, name, inGlobal ? 1 : 0, inStation ? 1 : 0, inSeen ? 1 : 0, blockedNow ? 1 : 0);
    }
    LogInfo("=== End DumpAllRadioCategoriesToLog ===");

    return static_cast<int>(allHashes.size());
}

LiveStats GetLiveStats() {
    LiveStats s;
    s.hooksInstalled       = g_hooksActive.load(std::memory_order_acquire);
    s.totalCandidateChecks = g_totalCandidateChecks.load(std::memory_order_relaxed);
    s.blockedCandidates    = g_blockedCandidates.load(std::memory_order_relaxed);
    s.forcedAdvertsBlocked = g_forcedAdvertsBlocked.load(std::memory_order_relaxed);
    s.chooseRedirects      = g_chooseRedirects.load(std::memory_order_relaxed);
    s.autoSkips            = g_autoSkips.load(std::memory_order_relaxed);
    return s;
}

void RecordAutoSkip() {
    g_autoSkips.fetch_add(1, std::memory_order_relaxed);
}

} // namespace radiofilter
