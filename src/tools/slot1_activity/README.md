# Slot-1 activity experiment

This builds a modified Simple DS Slot-1 Launcher from commit
`4c0d93a6ff7bde39f27300608ef94779d931826c`, licensed GPL-3.0-or-later.
[Upstream source and license](https://github.com/Lorenzooone/Simple-DS-Slot-1-Launcher/tree/4c0d93a6ff7bde39f27300608ef94779d931826c).
`launcher.patch` is the complete set of changes for this experiment. Run
`build.sh /path/to/slot1-activity.nds` with BlocksDS, Git and Python 3 installed.

Upload `slot1-activity.nds` via OpenDSi's Upload mode. The file goes in `/roms/nds/`.
OpenDSi 0.5.8.6 detects it when the Slot-1 shortcut is selected. To restore the
standard Slot-1 launcher, remove this experimental file via Upload mode.

The experimental launcher forces DS (NTR) mode on a retail DSi to reserve WRAM
for its ARM7 VBlank hook, enables internal SD access, and enables the upstream
power-button hook. DSi mode titles may require their regular launcher instead.
The hook verifies the pending record's allocation and identity before writing.
It checkpoints after one second and then every 60 seconds, and tries a final
write on reset or normal power-off. Abrupt power loss can lose the last interval.
OpenDSi 0.5.8.9 and later group Slot-1 activity by the cartridge Game Code; the
DSpico is a single title across supported firmware versions. Older sessions
without a Game Code remain grouped under Slot-1. The existing experimental
launcher preserves this metadata in the reserved bytes of the session record.

## Hardware test

1. Install OpenDSi 0.5.8.6 and upload the experimental launcher.
2. Start Slot-1 from the home screen and play for about 90 seconds.
3. Hold the Power button until the DSi shuts down; boot OpenDSi again.
4. Open Upload and download `http://<DSI-IP>/file?path=/OpenDSi/activity.v1`.
   If there is no record, also download `http://<DSI-IP>/file?path=/OpenDSi/slot1-activity.log`
   (launcher-side mapping diagnostic).
5. On a computer, run `python3 src/tools/activity_summary.py activity.v1`.
   A successful test has a cartridge session lasting around 90 seconds if the final
   write passed or around 61 seconds if only the periodic checkpoint passed.
6. Repeat the test to confirm the record is aggregated only once per launch.

The binary log stores a session identity, local RTC timestamp, duration in
seconds, game path and title, and whether the duration is a checkpoint or final
measurement. The summary derives first/last play date, play count, total time,
and average time per session. SD GBA and retail NDS use the same format.
