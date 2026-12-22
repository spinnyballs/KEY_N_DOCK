// Who may connect, pair and receive keys over Bluetooth (ble_policy.c).
#include <cstdint>
#include <cstdio>
#include <random>

#include "check.hpp"
#include "knd/vault/app.hpp"
#include "knd_comms/ble_policy.h"
#include "knd_comms/comms_core.h"

namespace {

// Slot 1's host is connected and encrypted.
knd_ble_policy up(std::uint32_t now = 0) {
  knd_ble_policy p{};
  CHECK(knd_ble_policy_start(&p, 1, true));
  CHECK(knd_ble_policy_connected(&p, 1, true, now));
  CHECK(knd_ble_policy_security(&p, true));
  return p;
}

// PAIR on slot 2, a phone connected and started its one pairing attempt.
knd_ble_policy mid_pairing(std::uint32_t now = 0) {
  knd_ble_policy p{};
  knd_ble_policy_pair(&p, 2, now);
  CHECK(knd_ble_policy_connected(&p, 2, false, now));
  CHECK(knd_ble_policy_may_pair(&p, now));
  return p;
}

// The window is shut: silent, link cut, no passkey, no pairing, LED told once.
void check_closed(knd_ble_policy& p) {
  CHECK(p.mode == KND_BLE_OFF);
  CHECK(knd_ble_policy_adv(&p) == KND_BLE_ADV_NONE);
  CHECK_EQ(knd_ble_policy_must_drop(&p), p.linked);
  CHECK(!knd_ble_policy_passkey_ok(&p));
  CHECK(!knd_ble_policy_may_pair(&p, 0));
  CHECK(!knd_ble_policy_secure(&p));
  CHECK(knd_ble_policy_take_event(&p) == KND_BLE_EV_CLOSED);
  CHECK(knd_ble_policy_take_event(&p) == KND_BLE_EV_NONE);
}

void limits_match_the_vault() {
  CHECK_EQ(KND_BLE_PAIR_WINDOW_MS, knd::vault::App::kCommsOffMs * 3U);
  CHECK(KND_BLE_SECURE_MS < KND_COMMS_HOLD_MS);
}

void starts_silent() {
  knd_ble_policy p{};
  CHECK(knd_ble_policy_adv(&p) == KND_BLE_ADV_NONE);
  CHECK(!knd_ble_policy_connected(&p, 0, true, 0));  // nobody asked for a link
  CHECK(knd_ble_policy_must_drop(&p));
  CHECK(!knd_ble_policy_secure(&p));
}

void normal_mode_only_the_slots_host() {
  knd_ble_policy p{};
  CHECK(knd_ble_policy_start(&p, 1, true));
  CHECK(knd_ble_policy_adv(&p) == KND_BLE_ADV_HIDDEN);
  // A stranger, and the host of another slot.
  CHECK(!knd_ble_policy_connected(&p, 1, false, 0));
  CHECK(knd_ble_policy_must_drop(&p));
  CHECK(knd_ble_policy_adv(&p) == KND_BLE_ADV_NONE);  // one link at a time
  CHECK(!knd_ble_policy_security(&p, true));          // even if it encrypts
  CHECK(!knd_ble_policy_secure(&p));
  knd_ble_policy_disconnected(&p);
  CHECK(knd_ble_policy_adv(&p) == KND_BLE_ADV_HIDDEN);
  CHECK(!knd_ble_policy_connected(&p, 0, true, 0));
  knd_ble_policy_disconnected(&p);
  // The right one: keys only once the link is at L4.
  CHECK(knd_ble_policy_connected(&p, 1, true, 0));
  CHECK(!knd_ble_policy_must_drop(&p));
  CHECK(!knd_ble_policy_secure(&p));
  CHECK(knd_ble_policy_security(&p, true));
  CHECK(knd_ble_policy_secure(&p));
  CHECK(knd_ble_policy_take_event(&p) == KND_BLE_EV_NONE);
}

void no_bond_no_advert() {
  knd_ble_policy p = up();
  CHECK(!knd_ble_policy_start(&p, 3, false));
  CHECK(p.mode == KND_BLE_OFF);
  CHECK(knd_ble_policy_adv(&p) == KND_BLE_ADV_NONE);
  CHECK(knd_ble_policy_must_drop(&p));  // slot 1's host goes too
  CHECK(!knd_ble_policy_secure(&p));
}

void normal_mode_never_pairs() {
  knd_ble_policy p = up();
  CHECK(!knd_ble_policy_may_pair(&p, 0));
  CHECK(!knd_ble_policy_passkey_ok(&p));
  // If the stack paired anyway: not accepted, link cut.
  CHECK(!knd_ble_policy_paired(&p, true, 0));
  CHECK(knd_ble_policy_must_drop(&p));
  CHECK(p.mode == KND_BLE_NORMAL);
  // A host that tried to pair and was refused has lost its key: cut it.
  p = up();
  knd_ble_policy_pair_failed(&p);
  CHECK(knd_ble_policy_must_drop(&p));
  CHECK(knd_ble_policy_take_event(&p) == KND_BLE_EV_NONE);
}

void failed_encryption_drops() {
  knd_ble_policy p{};
  CHECK(knd_ble_policy_start(&p, 1, true));
  CHECK(knd_ble_policy_connected(&p, 1, true, 0));
  CHECK(!knd_ble_policy_security(&p, false));
  CHECK(knd_ble_policy_must_drop(&p));
  // A later "success" on the same link doesn't bring it back.
  CHECK(!knd_ble_policy_security(&p, true));
  CHECK(!knd_ble_policy_secure(&p));
  // The host may try again: the slot stays in NORMAL.
  knd_ble_policy_disconnected(&p);
  CHECK(knd_ble_policy_adv(&p) == KND_BLE_ADV_HIDDEN);
}

// The name and the like: open to all in PAIR HOST, else only at L4.
void names_are_not_for_strangers() {
  knd_ble_policy p{};
  CHECK(!knd_ble_policy_may_read(&p));
  CHECK(knd_ble_policy_start(&p, 1, true));
  CHECK(knd_ble_policy_connected(&p, 1, true, 0));  // or someone with that host's old address
  CHECK(!knd_ble_policy_may_read(&p));
  CHECK(knd_ble_policy_security(&p, true));
  CHECK(knd_ble_policy_may_read(&p));
  CHECK(knd_ble_policy_start(&p, 0, true));  // other slot: this link is on its way out
  CHECK(!knd_ble_policy_may_read(&p));
  p = mid_pairing();
  CHECK(knd_ble_policy_may_read(&p));
  CHECK(!knd_ble_policy_security(&p, false));
  CHECK(!knd_ble_policy_may_read(&p));
}

void slow_encryption_drops() {
  const std::uint32_t t0 = 0xFFFFF000U;  // also across the 32-bit wrap
  knd_ble_policy p{};
  CHECK(knd_ble_policy_start(&p, 1, true));
  CHECK(knd_ble_policy_connected(&p, 1, true, t0));
  knd_ble_policy_tick(&p, t0 + KND_BLE_SECURE_MS - 1U);
  CHECK(!knd_ble_policy_must_drop(&p));
  knd_ble_policy_tick(&p, t0 + KND_BLE_SECURE_MS);
  CHECK(knd_ble_policy_must_drop(&p));
  CHECK(p.mode == KND_BLE_NORMAL);
  // An encrypted link has no time limit here.
  knd_ble_policy q = up(t0);
  knd_ble_policy_tick(&q, t0 + 10U * KND_BLE_SECURE_MS);
  CHECK(knd_ble_policy_secure(&q));
}

// The main loop reads the clock, then a Bluetooth thread stamps the link a
// moment later: "now" is behind, which must not count as a long time.
void a_clock_slightly_behind_is_harmless() {
  knd_ble_policy p{};
  CHECK(knd_ble_policy_start(&p, 1, true));
  CHECK(knd_ble_policy_connected(&p, 1, true, 1001));
  knd_ble_policy_tick(&p, 1000);
  CHECK(!knd_ble_policy_must_drop(&p));
  knd_ble_policy_pair(&p, 2, 1001);
  knd_ble_policy_tick(&p, 1000);
  CHECK(p.mode == KND_BLE_PAIRING);
}

void mode_and_slot_changes_cut_the_old_host() {
  knd_ble_policy p = up();
  CHECK(knd_ble_policy_start(&p, 1, true));  // same slot again: link stays
  CHECK(!knd_ble_policy_must_drop(&p));
  CHECK(knd_ble_policy_secure(&p));
  CHECK(knd_ble_policy_start(&p, 0, true));
  CHECK(knd_ble_policy_must_drop(&p));
  CHECK(!knd_ble_policy_secure(&p));  // at once, not when the link is gone
  CHECK(knd_ble_policy_start(&p, 1, true));  // and back: it was told to go
  CHECK(!knd_ble_policy_secure(&p));
  p = up();
  CHECK(!knd_ble_policy_security(&p, false));
  CHECK(knd_ble_policy_start(&p, 1, true));  // a rejected link can't be saved by a new MODE_BLE
  CHECK(knd_ble_policy_must_drop(&p));
  p = up();
  knd_ble_policy_pair(&p, 1, 0);
  CHECK(knd_ble_policy_must_drop(&p));
  CHECK(!knd_ble_policy_may_pair(&p, 0));  // the old link can't use the window
  p = up();
  knd_ble_policy_off(&p);
  CHECK(knd_ble_policy_must_drop(&p));
  CHECK(knd_ble_policy_adv(&p) == KND_BLE_ADV_NONE);
  CHECK(knd_ble_policy_take_event(&p) == KND_BLE_EV_NONE);
}

void pairing_works_once() {
  knd_ble_policy p{};
  knd_ble_policy_pair(&p, 2, 1000);
  CHECK(knd_ble_policy_adv(&p) == KND_BLE_ADV_OPEN);
  CHECK(!knd_ble_policy_passkey_ok(&p));  // nobody is pairing yet
  CHECK(!knd_ble_policy_may_pair(&p, 1000));
  CHECK(knd_ble_policy_connected(&p, 2, false, 1000));
  CHECK(knd_ble_policy_may_pair(&p, 1000));
  CHECK(knd_ble_policy_passkey_ok(&p));
  CHECK(!knd_ble_policy_may_pair(&p, 1000));  // one attempt
  CHECK(knd_ble_policy_security(&p, true));   // L4 comes before "paired"
  CHECK(!knd_ble_policy_secure(&p));          // no keys until the bond is stored
  CHECK(knd_ble_policy_paired(&p, true, 1000));
  CHECK(p.mode == KND_BLE_NORMAL);
  CHECK(knd_ble_policy_secure(&p));
  CHECK(!knd_ble_policy_passkey_ok(&p));
  CHECK(!knd_ble_policy_may_pair(&p, 1000));
  CHECK(knd_ble_policy_take_event(&p) == KND_BLE_EV_PAIRED);
  // The window's clock no longer matters; after a drop the slot is hidden.
  knd_ble_policy_tick(&p, 1000 + 2U * KND_BLE_PAIR_WINDOW_MS);
  CHECK(knd_ble_policy_secure(&p));
  knd_ble_policy_disconnected(&p);
  CHECK(knd_ble_policy_adv(&p) == KND_BLE_ADV_HIDDEN);
}

// Zephyr may report "paired" before "security changed" (bt_conn_security_changed
// runs the SMP code first). A slow typist must not lose the link in between.
void paired_before_l4_is_reported() {
  knd_ble_policy p = mid_pairing(0);
  CHECK(knd_ble_policy_paired(&p, true, 25000));
  CHECK(!knd_ble_policy_secure(&p));
  knd_ble_policy_tick(&p, 25001);
  CHECK(!knd_ble_policy_must_drop(&p));
  CHECK(knd_ble_policy_security(&p, true));
  CHECK(knd_ble_policy_secure(&p));
  // It still has to come.
  p = mid_pairing(0);
  CHECK(knd_ble_policy_paired(&p, true, 25000));
  knd_ble_policy_tick(&p, 25000 + KND_BLE_SECURE_MS);
  CHECK(knd_ble_policy_must_drop(&p));
}

void one_failed_attempt_closes_the_window() {
  knd_ble_policy p = mid_pairing();
  knd_ble_policy_pair_failed(&p);  // wrong code
  check_closed(p);
  knd_ble_policy_disconnected(&p);
  CHECK(knd_ble_policy_adv(&p) == KND_BLE_ADV_NONE);  // stays shut
  CHECK(!knd_ble_policy_connected(&p, 2, false, 0));
  p = mid_pairing();
  CHECK(!knd_ble_policy_security(&p, false));
  check_closed(p);
  p = mid_pairing();
  knd_ble_policy_disconnected(&p);  // walked away while the code was asked
  check_closed(p);
  p = mid_pairing();
  CHECK(knd_ble_policy_security(&p, true));
  CHECK(!knd_ble_policy_paired(&p, false, 0));  // paired but did not keep a key
  check_closed(p);
}

void a_visit_without_pairing_keeps_the_window() {
  knd_ble_policy p{};
  knd_ble_policy_pair(&p, 2, 0);
  CHECK(knd_ble_policy_connected(&p, 2, false, 0));
  CHECK(!knd_ble_policy_security(&p, false));  // e.g. a phone with an old key
  CHECK(knd_ble_policy_must_drop(&p));
  knd_ble_policy_disconnected(&p);
  CHECK(knd_ble_policy_adv(&p) == KND_BLE_ADV_OPEN);
  // One that connects and does nothing can't block the user's phone.
  CHECK(knd_ble_policy_connected(&p, 2, false, 5000));
  knd_ble_policy_tick(&p, 5000 + KND_BLE_PAIR_IDLE_MS - 1U);
  CHECK(!knd_ble_policy_must_drop(&p));
  knd_ble_policy_tick(&p, 5000 + KND_BLE_PAIR_IDLE_MS);
  CHECK(knd_ble_policy_must_drop(&p));
  CHECK(!knd_ble_policy_may_pair(&p, 40000));  // too late on this link
  knd_ble_policy_disconnected(&p);
  CHECK(knd_ble_policy_adv(&p) == KND_BLE_ADV_OPEN);
  CHECK(knd_ble_policy_connected(&p, 2, false, 41000));
  CHECK(knd_ble_policy_may_pair(&p, 41000));
  // Typing the code may take longer than the idle limit.
  knd_ble_policy_tick(&p, 41000 + KND_BLE_PAIR_IDLE_MS + 1U);
  CHECK(!knd_ble_policy_must_drop(&p));
}

void window_times_out() {
  const std::uint32_t t0 = 0xFFFF0000U;
  knd_ble_policy p{};
  knd_ble_policy_pair(&p, 2, t0);
  knd_ble_policy_tick(&p, t0 + KND_BLE_PAIR_WINDOW_MS - 1U);
  CHECK(knd_ble_policy_adv(&p) == KND_BLE_ADV_OPEN);
  knd_ble_policy_tick(&p, t0 + KND_BLE_PAIR_WINDOW_MS);
  check_closed(p);
  // Also when no tick came in time, and in the middle of an attempt.
  knd_ble_policy_pair(&p, 2, t0);
  CHECK(knd_ble_policy_connected(&p, 2, false, t0));
  CHECK(!knd_ble_policy_may_pair(&p, t0 + KND_BLE_PAIR_WINDOW_MS));
  p = mid_pairing(t0);
  knd_ble_policy_tick(&p, t0 + KND_BLE_PAIR_WINDOW_MS);
  check_closed(p);
}

void new_command_forgets_old_news() {
  knd_ble_policy p = mid_pairing();
  knd_ble_policy_pair_failed(&p);
  CHECK(knd_ble_policy_start(&p, 1, true));
  CHECK(knd_ble_policy_take_event(&p) == KND_BLE_EV_NONE);
  // The old link's failure arrives after a new PAIR: the new window stays.
  p = mid_pairing();
  knd_ble_policy_pair(&p, 3, 0);
  knd_ble_policy_pair_failed(&p);
  CHECK(!knd_ble_policy_paired(&p, true, 0));  // nor may it finish pairing
  knd_ble_policy_disconnected(&p);
  CHECK(knd_ble_policy_adv(&p) == KND_BLE_ADV_OPEN);
  CHECK(knd_ble_policy_take_event(&p) == KND_BLE_EV_NONE);
}

// Random orders of events: the promises hold after every step.
void fuzz() {
  std::mt19937 rng(7);
  knd_ble_policy p{};
  std::uint32_t now = 0;
  bool bond[KND_BLE_SLOTS] = {};
  bool link_bonded = false;
  int accepted = 0, secure = 0;
  bool window_paired = true;  // an attempt was already accepted in this window
  for (int i = 0; i < 500000; ++i) {
    const auto slot = static_cast<std::uint8_t>(rng() % KND_BLE_SLOTS);
    now += rng() % 4 == 0 ? rng() % 20000 : rng() % 50;
    // Commands are rarer than events, so links get time to come up.
    const unsigned what = rng() % 10;
    switch (what < 3 && rng() % 6 != 0 ? 9 : what) {
      case 0: CHECK_EQ(knd_ble_policy_start(&p, slot, bond[slot]), bond[slot]); break;
      case 1:
        bond[slot] = false;
        knd_ble_policy_pair(&p, slot, now);
        window_paired = false;
        break;
      case 2:
        if (rng() % 8 == 0) {
          for (bool& b : bond) b = false;
          knd_ble_policy_off(&p);
        }
        break;
      case 3:
        if (!p.linked) {
          link_bonded = bond[slot] && rng() % 2 == 0;
          (void)knd_ble_policy_connected(&p, slot, link_bonded, now);
        }
        break;
      case 4: knd_ble_policy_disconnected(&p); break;
      case 5:
        if (p.linked && knd_ble_policy_may_pair(&p, now)) {
          CHECK(!window_paired);
          window_paired = true;
          ++accepted;
        }
        break;
      case 6:
        if (p.linked) (void)knd_ble_policy_security(&p, rng() % 3 != 0);
        break;
      case 7:
        if (p.linked && knd_ble_policy_paired(&p, rng() % 4 != 0, now)) link_bonded = bond[p.slot] = true;
        break;
      case 8:
        if (rng() % 3 == 0) knd_ble_policy_pair_failed(&p);
        break;
      default: knd_ble_policy_tick(&p, now); break;
    }
    if (knd_ble_policy_secure(&p)) {
      ++secure;
      CHECK(p.mode == KND_BLE_NORMAL && p.linked && p.link_slot == p.slot && bond[p.slot] && link_bonded);
      CHECK(!knd_ble_policy_must_drop(&p));
    }
    if (knd_ble_policy_adv(&p) == KND_BLE_ADV_OPEN) CHECK(p.mode == KND_BLE_PAIRING && !p.linked);
    if (knd_ble_policy_adv(&p) == KND_BLE_ADV_HIDDEN) CHECK(bond[p.slot] && !p.linked);
    if (knd_ble_policy_may_read(&p) && p.mode != KND_BLE_PAIRING) CHECK(p.link_l4 && !knd_ble_policy_must_drop(&p));
    if (knd_ble_policy_passkey_ok(&p)) CHECK(p.mode == KND_BLE_PAIRING && window_paired && p.linked);
  }
  CHECK(accepted > 100);
  CHECK(secure > 100);
  std::printf("  fuzz: %d pairings accepted, secure in %d steps\n", accepted, secure);
}

}  // namespace

int main() {
  limits_match_the_vault();
  starts_silent();
  normal_mode_only_the_slots_host();
  no_bond_no_advert();
  normal_mode_never_pairs();
  failed_encryption_drops();
  names_are_not_for_strangers();
  slow_encryption_drops();
  a_clock_slightly_behind_is_harmless();
  mode_and_slot_changes_cut_the_old_host();
  pairing_works_once();
  paired_before_l4_is_reported();
  one_failed_attempt_closes_the_window();
  a_visit_without_pairing_keeps_the_window();
  window_times_out();
  new_command_forgets_old_news();
  fuzz();
  return check::finish("test_ble_policy");
}
