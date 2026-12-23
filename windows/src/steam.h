#pragma once
#include "common.h"
/* Steam as installed on this PC, empty if it is not there. */
std::wstring steam_folder();
/* Asks Steam for the game. Never starts anything else. */
bool steam_launch();

/* Reads from Steam's own files which achievements of the game are unlocked. Never writes there. Same order as SteamAchievements on the Mac. */
class Achievements {
public:
    explicit Achievements(const std::wstring &folder) : folder(folder) {}
    /* Bit n = trophy n of the Vita package; bit 0, the platinum, is never set. false if Steam has nothing yet. */
    bool unlocked(uint64_t &mask);
private:
    std::wstring folder, last_file;
    uint64_t last_time = 0, last_mask = 0;
    bool known = false;
    std::vector<std::pair<std::string, int>> order;
    void read_order();
};
