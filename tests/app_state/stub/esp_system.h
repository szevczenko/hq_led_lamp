/**
 * @file esp_system.h
 * @brief Stub of the ESP-IDF system API for the supervisor host tests
 *        (TASK-506A)
 *
 * The supervisor's only use is esp_restart() on the re-provisioning path,
 * which the HA profile never reaches (it has no bootstrap enrollment).  The
 * test double records the call instead of terminating the test process.
 */
#ifndef KLC_TEST_STUB_ESP_SYSTEM_H
#define KLC_TEST_STUB_ESP_SYSTEM_H

void esp_restart(void);

#endif /* KLC_TEST_STUB_ESP_SYSTEM_H */
