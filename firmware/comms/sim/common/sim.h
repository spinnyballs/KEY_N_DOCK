/* Shared by the three simulated devices (Key, phone, stranger): prints with a
 * time stamp, checks, and the test table BabbleSim starts tests from. */
#ifndef KND_SIM_H
#define KND_SIM_H

#include <stdint.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/printk.h>

#include "bs_types.h"
#include "bstests.h"

extern enum bst_result_t bst_result;
extern const char* sim_who; /* printed with every line */
extern int sim_bad;         /* failed checks */

#define SAY(fmt, ...) printk("%7u %-8s " fmt "\n", k_uptime_get_32(), sim_who, ##__VA_ARGS__)
#define CHECK(c)                        \
  do {                                  \
    const bool good_ = (c);             \
    SAY("%s: %s", good_ ? "ok " : "BAD", #c); \
    if (!good_) ++sim_bad;              \
  } while (0)

/* Last line of every test. A test that never gets here fails: BabbleSim
 * starts with "not passed". */
static inline void sim_done(void) {
  SAY("done, %d bad", sim_bad);
  bst_result = sim_bad == 0 ? Passed : Failed;
}

static inline void sim_tick(bs_time_t t) { ARG_UNUSED(t); }
#define SIM_TEST(name, args) \
  {.test_id = #name, .test_descr = #name, .test_main_f = name, .test_args_f = (args), .test_tick_f = sim_tick}

/* One device program: its tests, picked with -testid=<name>. */
#define SIM_MAIN(tests)                                                                            \
  const char* sim_who = "?";                                                                       \
  int sim_bad;                                                                                     \
  static struct bst_test_list* add_tests(struct bst_test_list* l) { return bst_add_tests(l, tests); } \
  bst_test_install_t test_installers[] = {add_tests, NULL};                                        \
  int main(void) {                                                                                 \
    bst_main();                                                                                    \
    return 0;                                                                                      \
  }

#endif
