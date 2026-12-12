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

## ThingsBoard-profile rollback (TASK-515 finding)

* The ThingsBoard profile does **not** reach ThingsBoard on this board at the
  tree's tracked `sdkconfig.defaults`: `X509 - Certificate verification failed`
  / `-0x2700` / `safe-off`. It does connect with
  `CONFIG_MBEDTLS_SSL_IN_CONTENT_LEN=4096`. That one symbol is the entire
  difference between the two generated configs; it is an open item
  (`docs/HA_MIGRATION_PLAN.md` §8.4), **not** adopted — do not "fix" it by
  editing `sdkconfig.defaults` without its own task.
* Building a second profile: give it its own `-B` directory *and* its own
  `-DSDKCONFIG`, e.g.
  `idf.py -B build/tb515 -DSDKCONFIG=build/tb515/sdkconfig -DHQ_PROFILE=thingsboard build`.
  Reusing the tree's `build/` and `sdkconfig` swaps the HA image out from under
  you.
* Probe a config change from an untracked defaults file instead of editing the
  tracked one:
  `-DSDKCONFIG_DEFAULTS="sdkconfig.defaults;/tmp/probe_defaults"`. Afterward
  `diff` the two generated `sdkconfig`s to prove what actually changed.
* **Remove probe build directories before the configured gate.**
  `idf_monitor` globs `build/**/*.elf`, so leftover `build/tb515*/` directories
  make it print `WARNING: Checksum mismatch between flashed and built
  applications` — a false alarm, but it muddies the evidence.
* Returning to the HA profile after a TB test does not need re-provisioning: the
  HA volume comes back from the read-back you took before the drill
  (`write_flash 0x3A0000 <read-back>`), then the unchanged HA image.
* Restoration ≠ reconnection. Verify both, separately: the restored `Firmware:`
  stamp and the `mqtt_cfg: loaded … port=…` line prove the restore, and only a
  `Connected …` / `online (session …)` line proves the session.
* The ThingsBoard tenant API key in `thingboard_tenant_api_key` **expired**
  (`HTTP 401 "API key is expired"`). `POST /api/auth/login` still works and
  returns a JWT for the `X-Authorization: Bearer …` form, which the RPC and
  shared-attribute endpoints need anyway. Pass the login and the token through
  environment variables, never on a command line that ends up in a log.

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
* **Both profiles are permanent** (D1 closed as retain, TASK-517). Flipping
  back to the ThingsBoard profile needs its documents — the HA migration
  rewrote `/config/mqtt.json` to `port=8884` — and the tracked
  `CONFIG_MBEDTLS_SSL_IN_CONTENT_LEN=16384` makes its handshake fail
  (`-0x2880`/`-0x2700` → `safe-off`, §8.4). So the configured
  `flash`+`monitor` loop, run against the default profile, leaves the board on
  a `safe-off` TB image: re-flash the HA image afterwards
  (`idf.py -B build/ci-profiles/homeassistant -DSDKCONFIG=build/ci-profiles/homeassistant/sdkconfig -DHQ_PROFILE=homeassistant -p /dev/ttyUSB1 flash`)
  and confirm `--> online` with no storage write. The storage partition is
  untouched by a flash, so the HA documents survive.
* A stale certificate or a mismatched `mqtt.json`/image pair parks the machine
  at `safe-off` with bounded retries — never a plaintext fallback.
* Gate scripts: `bash scripts/ci/host_matrix.sh` (14 projects / 26 ctest tests),
  `python3 scripts/ci/check_migration_gates.py`, `bash scripts/ci/profile_builds.sh`.
  Gate 10 pins the retained ThingsBoard profile after TASK-517: do not delete
  `components/tb_*`, `tests/tb_application`, `main/session_thingsboard.c` or
  `scripts/thingsboard/` — D1 is closed as **retain**, so a removal needs its own
  task, its own approval and its own gate change.
* Never edit `platform/hq_platform`; platform gaps become separate platform tasks.

## Documentation map (after TASK-517)

* `README.md` documents **both** profiles: the `HQ_PROFILE`→defconfig mapping,
  the HA broker document (`mqtts://home-assistance.local:8884`, mTLS,
  `skip_verify` rejected), the D6 serial provisioning channel, the native
  dimmable light control surface, the D4 last-will/clean-`offline` availability
  behaviour and the D5/D8 fail-off rules. Its "Verification" section says which
  two scripts are the gates and its "Targets" table lists the HA HIL stages with
  their **run/not run** status.
* `docs/HA_MIGRATION_PLAN.md` §7 holds the executed acceptance records
  (§7.1a TASK-512, §7.2a TASK-513, §7.3a TASK-514, §7.4a TASK-515); §10 is the
  TASK-516 closeout summary (per-stage outcome, gates, open deferrals); §11 is
  the TASK-517 disposition record (D1 **closed as retain** on 2026-12-12: which
  paths stay, why the remove branch was not taken, the checks run). §8.4 is the
  open ThingsBoard-profile defect — retention does **not** close it.
* `components/ha_application/README.md` mirrors the `tb_application` rigor:
  purpose, platform primitives with file/line evidence, wire contract per topic,
  state document per member, command table, fail-off table, test inventory
  (62 cases / 5 executables). Keep the line references current when you touch
  `ha_application.c` or the platform integration — they are the evidence the
  task asks for.
* `components/tb_application/README.md` opens with the same profile status from
  the other side: the component is retained as the **ThingsBoard-profile**
  application layer and names `ha_application` as its HA counterpart. Do not
  delete it or its `tests/tb_application` project — D1 is closed as retain.
* `docs/CLEANUP_INVENTORY.md` §12 records the cleanup outcome of the migration
  and the deferrals it leaves (D3, R7, R8, §8.4, C-05, production readiness);
  §13 records the TASK-517 disposition and its effect on each row. Do not turn a
  "not run" into a "pass" there.
* `check_migration_gates.py` gate 1 regex is `pinned to commit\`<40 hex>\`` — if
  the README pin sentence is reworded, update the gate, not the pin.

