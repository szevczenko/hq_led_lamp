# Agent notes for hq_led_lamp

Repo-specific facts that cost time to rediscover. Nothing here overrides
`docs/HA_MIGRATION_PLAN.md` or `TESTING.md`; those are the contracts.

## Toolchain

* `esptool` / `idf.py` only exist after `source /home/dima/projects/esp-idf/export.sh`
  (that also puts `python3` on the IDF venv, where `python3 -m esptool` works).
  Without it `python3 -m esptool` fails with `No module named esptool`.
* `littlefs_util` is outside the tree at
  `/home/dima/projects/hq_workspace/littlefs_util` — not on `PATH`, so pass
  `--littlefs-tool` to the manufacturing scripts.
* Profiles: `idf.py -DHQ_PROFILE=homeassistant …` for the HA image, plain
  `idf.py …` for ThingsBoard (the default). Always `fullclean` between them.

## Operator-local material (never commit, never print)

* Certificates: `/home/dima/projects/hq_workspace/tmp/hq-mqtt-certs-20261209`
  (`ca.crt`, `client.crt`, `client.key`, `server.crt`, `server.key`).
* HA token: `/home/dima/projects/hq_workspace/ha-token`, read into `HQ_HA_TOKEN`.
* Device backups and boot-log captures: `/home/dima/projects/hq_workspace/backups/<name>-<UTC>/`
  with `SHA256SUMS` / `LOG_SHA256SUMS`. Storage dumps carry the ThingsBoard
  token and the device private key — record sizes and hashes only.

## On-device (HIL) sequence that works on /dev/ttyUSB1

1. Record HEAD, gitlink, submodule revision, clean worktrees.
2. Back up `0x20000`/`0x1C0000`, `0x1E0000`/`0x1C0000`, `0x3A0000`/`0x60000`,
   `0x10000`/`0x2000` with `esptool read_flash` **before any write**, then
   `sha256sum -c`.
3. Provision: `provision_ha_device.py --existing-image <storage read-back>`
   then `generate_ha_payload.py` on the same image, both `--skip-flash`, then
   one `write_flash` of the result at `0x3A0000`.
4. `idf.py -DHQ_PROFILE=homeassistant fullclean && build && -p /dev/ttyUSB1 flash`,
   then `timeout 1m idf.py monitor > /tmp/hq_led_lamp_esp.log` and
   `! grep -q 'Backtrace:' /tmp/hq_led_lamp_esp.log`.
5. OTA confirmation evidence needs `PENDING_VERIFY`, which only
   `tests/ota/hil_boot_confirm.py stage` produces. Capture it **before** the
   last `idf.py flash`: `ota_data_initial.bin` re-selects `ota_0` as `VALID` and
   erases the staged entry.

## Capturing a specific boot (reset/restart cases)

* `idf.py monitor` does not reliably reset-and-capture: a reader started *after*
  the reset loses the ROM banner and the `Firmware:` line. Open `/dev/ttyUSB1`
  at 115200 with pyserial, hold `RTS` low ~250 ms, then read ~40 s — the capture
  then starts at `rst:0x1 (POWERON_RESET)`.
* `tests/ota/hil_boot_confirm.py stage` leaves the chip in the ROM loader
  (`--after no_reset`), so the **next** reset is the only boot that can confirm,
  and `idf.py flash` (re)writes `ota_data_initial.bin`, destroying the staged
  entry. Order: flash → stage → reset.
* The broker host (`home-assistance.local`, `192.168.1.2`) is reachable but not
  administrable (no SSH key, no `sudo`). To force an **unclean** device
  disconnect, connect a second MQTT client with the device's client id
  (`mosquitto_sub -i klc-kitchen-99 …`): the broker closes the older session and
  the will fires exactly as on a broker stop. Keep re-taking the id to hold the
  device out; stop and it reconnects by itself.
* The lamp is RGB (`CONFIG_KLC_LAMP_TYPE_RGB`) on GPIO 18/19/21, so a "bright"
  answer needs a non-zero level per channel; observe the physical state through
  HA (`light.klc_kitchen_99_light`) rather than assuming.

## Gotchas

* `idf.py flash` always writes `ota_0`; a confirmed `ota_1` image is de-selected.
* The tracked `sdkconfig.defaults` selects the **RGB** lamp, so
  `lamp_control` scales each channel by its own level. Every
  `ha_application` host suite initialises a **single-channel** lamp, so a
  channel bug is invisible to the whole host matrix — `ha_app_apply_command()`
  must name the RGB levels itself (`HA_APPLICATION_RGB_CHANNEL_LEVEL`), exactly
  as `tb_application` does, or the lamp answers `on:true` while staying dark
  (TASK-513).
* The HA profile has no SYNC gate and no OTA download/apply path (D3 = (c)).
  Only `osal_ota` confirms, and only from the supervisor's ONLINE arm.
* A stale certificate or a mismatched `mqtt.json`/image pair parks the machine
  at `safe-off` with bounded retries — never a plaintext fallback.
* Gate scripts: `bash scripts/ci/host_matrix.sh` (14 projects / 26 ctest tests),
  `python3 scripts/ci/check_migration_gates.py`, `bash scripts/ci/profile_builds.sh`.
* Never edit `platform/hq_platform`; platform gaps become separate platform tasks.
