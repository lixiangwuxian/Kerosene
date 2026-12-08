// Kerosene - Player.
//
// Every option here uses the natives and the re-apply rhythm ViceMenu ships with (tried in game on
// 2026-11-30): the game's own scripts set these states back, so toggles are re-applied every 500 ms
// (move rate every frame) and switching one off applies the "off" value once.
#include "kerosene.h"
#include "zh_cn.h"

namespace player {
namespace {
State S;
double g_nextSlow = 0;
int g_savedMaxWanted = -1;

void heal() {
    Ped p = game::me();
    ENTITY::SET_ENTITY_HEALTH(p, ENTITY::GET_ENTITY_MAX_HEALTH(p, FALSE), Entity{}, FALSE, FALSE);
    for (int i = 0; i < 6; ++i) {  // the six per-ped vitals {current, max}
        float mx = PED::VI_GET_PED_VITAL_MAX(p, i);
        if (mx > 0) PED::VI_SET_PED_VITAL(p, mx, i);
    }
}

void setWanted(int level) {
    Ped p = game::me();
    PLAYER::CLEAR_PLAYER_WANTED_LEVEL(p);
    if (level > 0) PLAYER::VI_RAISE_PLAYER_WANTED_LEVEL(p, level);  // only raises, hence the clear first
}

void neverWantedChanged() {
    Ped p = game::me();
    if (S.neverWanted) {
        g_savedMaxWanted = PLAYER::GET_MAX_WANTED_LEVEL();
        PLAYER::SET_MAX_WANTED_LEVEL(0);
        PLAYER::CLEAR_PLAYER_WANTED_LEVEL(p);
    } else {
        PLAYER::_SET_DISABLE_PLAYER_WANTED_LEVEL(p, FALSE);
        PLAYER::SET_MAX_WANTED_LEVEL(g_savedMaxWanted > 0 ? g_savedMaxWanted : 5);
    }
}
}  // namespace

// Run Speed. Why the old slider did nothing: SET_PED_MOVE_RATE_OVERRIDE drops any value above 1.15 (its handler
// at game+0x4BE35C0 returns early when rate > 1.15f), and Kerosene sent 1.1-3.0. In GTA VI the player's on-foot
// speed comes from the animation (root motion): SET_ENTITY_VELOCITY is overwritten the next frame and warping the
// ped every frame stops it dead. What does move a sprinting player is a small relative forward force of type 1
// (measured in game 2026-12-02: sprint peak 7.0 m/s -> 7.5 m/s at 0.6, 7.8 m/s at 1.0; a type-0 push of 3.0 flung
// the player 230 m, so pushes are kept small and stop in the air or above the target speed).
// So: the move rate goes to min(mult, 1.15) and a proportional push holds about mult x the normal speed, up to
// what the engine allows (roughly +15-20%).
void runBoost(const Ped& p, float mult) {
    PED::SET_PED_MOVE_RATE_OVERRIDE(p, std::min(mult, 1.15f));
    if (mult <= 1.001f) return;
    if (!PED::IS_PED_ON_FOOT(p) || ENTITY::IS_ENTITY_IN_AIR(p) || PED::IS_PED_RAGDOLL(p) || PED::IS_PED_SWIMMING(p) ||
        PED::IS_PED_CLIMBING(p) || PED::IS_PED_FALLING(p))
        return;
    const float base = TASK::IS_PED_SPRINTING(p) ? 7.0f : TASK::IS_PED_RUNNING(p) ? 4.5f : TASK::IS_PED_WALKING(p) ? 1.6f : 0.f;
    if (base <= 0.f) return;
    const float hs = ENTITY::GET_ENTITY_SPEED(p);
    const float target = base * mult;
    if (hs < 0.8f || hs > target + 0.5f || hs > 12.f) return;
    const float f = std::max(0.f, std::min(1.5f, 0.6f * (target - hs) + 0.3f));
    ENTITY::APPLY_FORCE_TO_ENTITY(p, 1, game::vec(0.f, f, 0.f), game::vec(0, 0, 0), 0, TRUE, TRUE, TRUE, FALSE, TRUE);
}

// The story wallet is inventory item 7C407083 in slot F8248DC6 of your story character; the record's quantity (+0x30) is the
// cash on the HUD (2480 -> 2447 when 33 was spent, 2026-12). This read is for the display; wallet.cpp changes it (research\cash\NOTES.md).
bool walletRecord(uint64_t guid[2], uint32_t* qty) {
    constexpr uint32_t kWalletItem = 0x7C407083u, kWalletSlot = 0xF8248DC6u;
    const int inv = vh::invoke<int>(0x5C09919CEC2DCB5Dull, game::basePed());  // _INVENTORY_GET_INVENTORY_ID_FROM_PED
    if (inv == -1) return false;
    alignas(16) uint64_t zero[8] = {}, g[8] = {}, d[16] = {};
    if (!vh::invoke<BOOL>(0xE7A37576779202C1ull, inv, zero, kWalletItem, kWalletSlot, g)) return false;  // INVENTORY_GET_GUID_FROM_ITEMID
    if (!vh::invoke<BOOL>(0x3B546F7668FF1710ull, inv, g, d, FALSE)) return false;                        // INVENTORY_GET_INVENTORY_ITEM
    guid[0] = g[0];
    guid[1] = g[1];
    memcpy(qty, reinterpret_cast<const uint8_t*>(d) + 0x30, 4);
    return true;
}

namespace {
// Player > Cash: "$12,345", refreshed at most twice a second while the row is on screen.
std::string cashText() {
    static double s_next = 0;
    static std::string s_text;
    const double t = util::now();
    if (t < s_next) return s_text;
    s_next = t + 0.5;
    uint64_t g[2] = {};
    uint32_t q = 0;
    if (!walletRecord(g, &q)) return s_text = "n/a";
    std::string digits = std::to_string(q), out;
    for (size_t i = 0; i < digits.size(); ++i) {
        if (i && (digits.size() - i) % 3 == 0) out += ',';
        out += digits[i];
    }
    return s_text = "$" + out;
}
}  // namespace

namespace {
int g_cashIdx = 3;  // $10,000
const int64_t kCashSteps[] = {1000, 2500, 5000, 10000, 15000, 20000};
std::string money(int64_t v) {
    std::string d = std::to_string(v), out;
    for (size_t i = 0; i < d.size(); ++i) {
        if (i && (d.size() - i) % 3 == 0) out += ',';
        out += d[i];
    }
    return "$" + out;
}
std::vector<std::string> cashLabels() {
    std::vector<std::string> v;
    for (int64_t a : kCashSteps) v.push_back(money(a));
    return v;
}
int g_buckIdx = 4;  // $100,000
const int64_t kBuckSteps[] = {1000, 5000, 15000, 50000, 100000, 500000, 1000000, 10000000, 100000000, 999999999};
std::vector<std::string> buckLabels() {
    std::vector<std::string> v;
    for (int64_t a : kBuckSteps) v.push_back(money(a));
    return v;
}
// Player > BuckMe: your bank balance as the game counts it (every bank account), at most once a second while on screen.
std::string buckText() {
    static double s_next = 0;
    static std::string s_text;
    const double t = util::now();
    if (t < s_next) return s_text;
    s_next = t + 1.0;
    int64_t all[4] = {};
    return s_text = wallet::balances(all) == wallet::Result::Ok ? money(all[1]) : "n/a";
}
void buckChange(bool absolute) {
    const int64_t amount = kBuckSteps[std::max(0, std::min(g_buckIdx, int(sizeof kBuckSteps / sizeof *kBuckSteps) - 1))];
    int64_t before = 0, after = 0;
    const wallet::Result r = absolute ? wallet::set(amount, &before, &after, wallet::Bucket::Bank)
                                      : wallet::add(amount, &before, &after, wallet::Bucket::Bank);
    if (r == wallet::Result::Ok) {
        util::notify("BuckMe %s -> %s. The game's bank screens show it once you open them", money(before).c_str(), money(after).c_str());
        if (after < before + amount && !absolute) util::notify("BuckMe holds at most %s here", money(wallet::kBuckMeCap).c_str());
    }
    else if (r == wallet::Result::AtLimit) util::notify("BuckMe is already at %s", money(wallet::kBuckMeCap).c_str());
    else util::notify("BuckMe not changed: %s", wallet::text(r));
}
void cashChange(bool absolute) {
    const int64_t amount = kCashSteps[std::max(0, std::min(g_cashIdx, int(sizeof kCashSteps / sizeof *kCashSteps) - 1))];
    int64_t before = 0, after = 0;
    const wallet::Result r = absolute ? wallet::set(amount, &before, &after) : wallet::add(amount, &before, &after);
    if (r == wallet::Result::Ok) {
        util::notify("Cash %s -> %s. The game shows it after your next purchase or shop visit", money(before).c_str(), money(after).c_str());
        if (after < before + amount && !absolute) util::notify("The wallet holds at most %s; bigger purchases come out of your BuckMe account", money(wallet::kWalletCap).c_str());
    }
    else util::notify("Cash not changed: %s", wallet::text(r));
}

// ---- Criminal Profile (internal name: Temperament, build 1.0.2.1 natives) ----
// CTemperamentManager maps joaat("jason")=0x257E5BAC and joaat("lucia")=0x2FE5AF54 to per-protagonist structs.
// Score range: [-100.0, +10.0]. Tiers (ScoreToTier): > -11 = Professional (7), -41..-11 = Hardened (5),
// -71..-41 = Violent (4), <= -71 = Psycho (2). State == 3 locks the character into Irredeemable.
constexpr uint32_t kJasonKey = 0x257E5BACu;
constexpr uint32_t kLuciaKey = 0x2FE5AF54u;
constexpr uint64_t kNatGetTempVal   = 0xDBC5FD94E329B1B7ull;
constexpr uint64_t kNatSetTempVal   = 0x4FA3A918D3A62600ull;
constexpr uint64_t kNatGetTempTier  = 0x6FD083FFCF8D1155ull;
constexpr uint64_t kNatGetTempState = 0x8E7E5529D775CC9Full;
constexpr uint64_t kNatSetTempState = 0xB99BA0E3611EFFBBull;

int g_profTarget = 0;       // 0 = Both, 1 = Jason, 2 = Lucia
int g_profPreset = 0;       // 0..5
float g_profScore = 10.0f;  // custom score slider [-100, +10]
double g_profCacheNext[2] = {0, 0};

bool tempSupported() {
    return nativeExists(kNatGetTempVal) && nativeExists(kNatSetTempVal) && nativeExists(kNatGetTempTier);
}
const char* tierNameZh(int tier, int state) {
    if (state == 3) return zh::trc("Irredeemable [Locked]");
    if (tier >= 7) return zh::trc("Professional");
    if (tier == 5) return zh::trc("Hardened");
    if (tier == 4) return zh::trc("Violent");
    return zh::trc("Psycho");
}
std::string profileText(uint32_t key, int slot) {
    static std::string s_txt[2];
    const double t = util::now();
    if (t < g_profCacheNext[slot]) return s_txt[slot];
    g_profCacheNext[slot] = t + 0.5;
    if (!tempSupported()) return s_txt[slot] = "n/a";
    const float val = vh::invoke<float>(kNatGetTempVal, key);
    const int tier = vh::invoke<int>(kNatGetTempTier, key);
    const int st = nativeExists(kNatGetTempState) ? vh::invoke<int>(kNatGetTempState, key) : 0;
    return s_txt[slot] = util::fmt("%s (%+.1f)", tierNameZh(tier, st), val);
}
void invalidateProfileCache() { g_profCacheNext[0] = g_profCacheNext[1] = 0; }

void applyTempOne(uint32_t key, float score, int state) {
    if (!tempSupported()) return;
    const float clamped = std::max(-100.0f, std::min(10.0f, score));
    if (nativeExists(kNatSetTempState) && state >= 0) vh::invoke<void>(kNatSetTempState, key, state);
    vh::invoke<void>(kNatSetTempVal, key, clamped);
}
void forTargetProtags(const std::function<void(uint32_t)>& fn) {
    if (g_profTarget == 0 || g_profTarget == 1) fn(kJasonKey);
    if (g_profTarget == 0 || g_profTarget == 2) fn(kLuciaKey);
}
void applyProfilePreset() {
    if (!tempSupported()) { util::notify("Criminal Profile natives unavailable"); return; }
    static const float kVals[] = {10.0f, -25.0f, -55.0f, -85.0f, -100.0f, -100.0f};
    static const int kStates[] = {0, 0, 0, 0, 0, 3};
    const int idx = std::max(0, std::min(g_profPreset, 5));
    forTargetProtags([&](uint32_t k) { applyTempOne(k, kVals[idx], kStates[idx]); });
    invalidateProfileCache();
    util::notify("Criminal Profile updated");
}
void applyCustomProfile() {
    if (!tempSupported()) { util::notify("Criminal Profile natives unavailable"); return; }
    forTargetProtags([&](uint32_t k) { applyTempOne(k, g_profScore, 0); });
    invalidateProfileCache();
    util::notify("Criminal Profile set to %+.1f", g_profScore);
}
void unlockIrredeemable() {
    if (!nativeExists(kNatSetTempState)) { util::notify("Criminal Profile natives unavailable"); return; }
    forTargetProtags([](uint32_t k) { vh::invoke<void>(kNatSetTempState, k, 0); });
    invalidateProfileCache();
    util::notify("Irredeemable lock cleared");
}
}  // namespace

State& state() { return S; }

void applyOffs(const State& b) {
    Ped p = game::me();
    if (!p.valid()) return;
    Ped sec = PLAYER::VI_GET_SECONDARY_PLAYER_PED();
    const bool hasSec = game::exists(sec) && sec != p;
    if (b.god && !S.god) {
        ENTITY::SET_ENTITY_INVINCIBLE(p, FALSE);
        ENTITY::SET_ENTITY_CAN_BE_DAMAGED(p, TRUE);
        if (hasSec) { ENTITY::SET_ENTITY_INVINCIBLE(sec, FALSE); ENTITY::SET_ENTITY_CAN_BE_DAMAGED(sec, TRUE); }
    }
    if (b.invisible && !S.invisible) ENTITY::SET_ENTITY_VISIBLE(p, TRUE);
    if (b.freeze && !S.freeze) ENTITY::FREEZE_ENTITY_POSITION(p, FALSE);
    if (b.policeIgnore && !S.policeIgnore) {
        PLAYER::SET_POLICE_IGNORE_PLAYER(p, FALSE);
        if (hasSec) PLAYER::SET_POLICE_IGNORE_PLAYER(sec, FALSE);
    }
    if (b.everyoneIgnore && !S.everyoneIgnore) {
        PLAYER::SET_EVERYONE_IGNORE_PLAYER(p, FALSE);
        if (hasSec) PLAYER::SET_EVERYONE_IGNORE_PLAYER(sec, FALSE);
    }
    if (b.noRagdoll && !S.noRagdoll) PED::SET_PED_CAN_RAGDOLL(p, TRUE);
    if (b.neverWanted != S.neverWanted) neverWantedChanged();
    if (std::fabs(b.runSpeed - 1.f) > 0.001f && std::fabs(S.runSpeed - 1.f) <= 0.001f) PED::SET_PED_MOVE_RATE_OVERRIDE(p, 1.0f);
    g_nextSlow = 0;  // apply the "on" side at once
}

void reset() {
    State before = S;
    S = State{};
    applyOffs(before);
}

int buildMenu() {
    int id = ui::create("Player", "player");
    // Each toggle remembers the state before the change so applyOffs() can undo exactly that.
    auto changed = [](bool State::*flag) {
        return [flag] { State b = S; b.*flag = !(S.*flag); applyOffs(b); };
    };
    ui::get(id)
        .toggle("God Mode", &S.god, "Invincible and immune to damage (both protagonists). Re-applied every half second, because the game's scripts reset it.",
                changed(&State::god))
        .toggle("Invisible", &S.invisible, "Hides your character.", changed(&State::invisible))
        .toggle("Freeze Player", &S.freeze, "Locks your character in place.", changed(&State::freeze));
    noclip::toggleRow(ui::get(id));
    firstperson::rows(ui::get(id));
    ui::get(id)
        .toggle("Police Ignore You", &S.policeIgnore, "Police won't react to either protagonist.", changed(&State::policeIgnore))
        .toggle("Everyone Ignores You", &S.everyoneIgnore, "No ped or guard reacts to either protagonist (great for co-op stealth).", changed(&State::everyoneIgnore))
        .toggle("Never Wanted", &S.neverWanted, "Keeps your wanted level at zero and the cap at 0 stars.", changed(&State::neverWanted))
        .action("Clear Wanted Level", "Clears your current wanted level.", [] {
            PLAYER::CLEAR_PLAYER_WANTED_LEVEL(game::me());
            util::notify("Wanted level cleared");
        })
        .integer("Wanted Level", &S.wanted, 0, 5, 1, "%d stars", "Pick a level, then use Set Wanted Level.")
        .action("Set Wanted Level", "Clears, then raises your wanted level to the value above.", [] {
            setWanted(S.wanted);
            util::notify("Wanted level %d", PLAYER::GET_PLAYER_WANTED_LEVEL(game::me()));
        });
    {
        const int profM = ui::create("Criminal Profile", "criminal_profile");
        ui::get(profM)
            .info("Jason Profile", "Jason's live Criminal Profile tier and internal score (-100 to +10).",
                  [] { return profileText(kJasonKey, 0); })
            .info("Lucia Profile", "Lucia's live Criminal Profile tier and internal score (-100 to +10).",
                  [] { return profileText(kLuciaKey, 1); })
            .list("Profile Target", &g_profTarget, {"Jason & Lucia", "Jason Only", "Lucia Only"},
                  "Choose which protagonist(s) the Criminal Profile controls below apply to.")
            .list("Profile Preset", &g_profPreset,
                  {"Professional (+10)", "Hardened (-25)", "Violent (-55)", "Psycho (-85)", "Psycho Min (-100)", "Irredeemable (Locked)"},
                  "Pick a Criminal Profile tier, then press Apply Profile Preset.")
            .action("Apply Profile Preset",
                    "Sets the selected protagonist(s) to the chosen tier immediately (and clears Irredeemable lock for non-Irredeemable presets).",
                    applyProfilePreset)
            .real("Custom Profile Score", &g_profScore, -100.0f, 10.0f, 5.0f, "%.1f",
                  "Exact internal Temperament score: > -11 Professional, -41..-11 Hardened, -71..-41 Violent, <= -71 Psycho.")
            .action("Apply Custom Profile Score",
                    "Applies the exact score above and clears any Irredeemable lock.",
                    applyCustomProfile)
            .action("Unlock Irredeemable",
                    "Clears the permanent Irredeemable lock flag (state -> 0) so the character can recover normally.",
                    unlockIrredeemable)
            .toggle("Lock Professional", &S.lockProfessional,
                    "Keeps the selected protagonist(s) locked at Professional (+10.0) so killing civilians never drops your Criminal Profile.");
        ui::get(id).link("Criminal Profile", profM,
                         "View and edit Jason & Lucia's Criminal Profile (Professional / Hardened / Violent / Psycho / Irredeemable), unlock Irredeemable, or lock at Professional.");
    }
    ui::get(id)
        .info("Cash", "Your story character's wallet as the game's inventory reports it, refreshed twice a second. Add Cash and Set Cash "
              "below change it. n/a while it can't be read.", cashText).exp()
        .list("Cash Amount", &g_cashIdx, cashLabels(), "The amount Add Cash adds, or Set Cash sets your wallet to. GTA VI caps pocket cash at $20,000 per character: above that, shops reject your purchases.").exp();
    {
        std::string why;
        const bool ok = wallet::supported(&why);
        const char* tail = " The Cash row above shows the new amount at once, but the game's own cash display only catches up after your next "
                           "purchase or when you open a shop. The wallet holds at most $20,000 (the game's own limit; shops take cash for purchases up to $1,000 "
                           "and charge bigger ones to your BuckMe account). Needs at least $1 in your wallet first (the game removes an empty cash item). "
                           "Works through the game's inventory code on game build 1.0.2.1 only.";
        ui::get(id)
            .action("Add Cash", ok ? std::string("Adds the Cash Amount to your wallet.") + tail : "Not available: " + why + ".", [] { cashChange(false); });
        if (ok) ui::get(id).exp(); else ui::get(id).na();
        ui::get(id)
            .action("Set Cash", ok ? std::string("Sets your wallet to exactly the Cash Amount.") + tail : "Not available: " + why + ".", [] { cashChange(true); });
        if (ok) ui::get(id).exp(); else ui::get(id).na();
        const char* buckTail = " Your bank balance is BuckMe plus any savings account; Add raises BuckMe. The row above shows the new balance at once; the "
                               "game's bank screens catch up when you open them. At most $999,999,999. Works through the game's inventory code on game build 1.0.2.1 only.";
        ui::get(id)
            .info("BuckMe", "Your bank balance as the game counts it (BuckMe plus any savings account), refreshed once a second. n/a while it can't be read.", buckText).exp()
            .list("BuckMe Amount", &g_buckIdx, buckLabels(), "The amount Add BuckMe adds to your BuckMe balance.").exp()
            .action("Add BuckMe", ok ? std::string("Adds the BuckMe Amount to your BuckMe balance.") + buckTail : "Not available: " + why + ".", [] { buckChange(false); });
        if (ok) ui::get(id).exp(); else ui::get(id).na();
        ui::get(id)
            .action("Set BuckMe", "Not available yet: setting the BuckMe balance doesn't work reliably, so it's switched off. Use Add BuckMe.", [] {})
            .na();
    }
    ui::get(id)
        .action("Heal & Restore Vitals", "Full health and all six vitals.", [] { heal(); util::notify("Healed"); })
        .real("Run Speed", &S.runSpeed, 1.0f, 1.5f, 0.05f, "%.2fx", "Faster walking, running and sprinting on foot. GTA VI drives on-foot speed from animation and ignores move rates above 1.15, so the gain tops out around +15-20%.",
              [] { if (std::fabs(S.runSpeed - 1.f) <= 0.001f) PED::SET_PED_MOVE_RATE_OVERRIDE(game::me(), 1.0f); })
        .toggle("No Ragdoll", &S.noRagdoll, "You don't fall over when hit.", changed(&State::noRagdoll))
        .toggle("Unlimited Stamina", &S.stamina, "Sprint forever.")
        .action("Bring Other Protagonist", "Moves the other story character in front of you.", [] {
            Ped o = PLAYER::VI_GET_SECONDARY_PLAYER_PED();
            if (!game::exists(o)) return util::notify("The other character is not available");
            game::teleport(o, game::offset(game::me(), 0, 2.5f, 0));
            util::notify("Brought the other character");
        });
    return id;
}

void tick(double now) {
    Ped p = game::me();
    if (!p.valid()) return;
    S.runSpeed = std::max(1.0f, std::min(1.5f, S.runSpeed));  // older settings allowed up to 3.0
    if (std::fabs(S.runSpeed - 1.f) > 0.001f) runBoost(p, S.runSpeed);
    if (S.neverWanted) {
        PLAYER::CLEAR_PLAYER_WANTED_LEVEL(p);
        PLAYER::_SET_DISABLE_PLAYER_WANTED_LEVEL(p, TRUE);
    }
    if (now < g_nextSlow) return;
    g_nextSlow = now + 0.5;
    Ped sec = PLAYER::VI_GET_SECONDARY_PLAYER_PED();
    const bool hasSec = game::exists(sec) && sec != p;
    if (S.god) {
        ENTITY::SET_ENTITY_INVINCIBLE(p, TRUE);
        ENTITY::SET_ENTITY_CAN_BE_DAMAGED(p, FALSE);
        if (hasSec) { ENTITY::SET_ENTITY_INVINCIBLE(sec, TRUE); ENTITY::SET_ENTITY_CAN_BE_DAMAGED(sec, FALSE); }
    }
    if (S.invisible) ENTITY::SET_ENTITY_VISIBLE(p, FALSE);
    if (S.freeze) ENTITY::FREEZE_ENTITY_POSITION(p, TRUE);
    if (S.policeIgnore) {
        PLAYER::SET_POLICE_IGNORE_PLAYER(p, TRUE);
        if (hasSec) PLAYER::SET_POLICE_IGNORE_PLAYER(sec, TRUE);
    }
    if (S.everyoneIgnore) {
        PLAYER::SET_EVERYONE_IGNORE_PLAYER(p, TRUE);
        if (hasSec) PLAYER::SET_EVERYONE_IGNORE_PLAYER(sec, TRUE);
    }
    if (S.neverWanted) PLAYER::SET_MAX_WANTED_LEVEL(0);
    if (S.noRagdoll) PED::SET_PED_CAN_RAGDOLL(p, FALSE);
    if (S.stamina) PED::_RESTORE_PED_STAMINA(p, 100.f);
    if (S.lockProfessional && tempSupported()) {
        forTargetProtags([](uint32_t k) { applyTempOne(k, 10.0f, 0); });
    }
}

}  // namespace player
