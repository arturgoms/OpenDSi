# OpenDSi 0.5.8.27 candidate: PKVault save sync

Based on published 0.5.8.26 (1358441). No Pokemon box editor or automatic transfers.

Settings > PKVault: integration toggle and server URL. Initial client supports HTTP with an IPv4 address and optional port/base path, such as http://192.168.1.16:3010. A browser hash route (#/storage) is discarded. HTTPS, authentication and hostname lookup are not implemented in this first LAN client.

When enabled, PKVault appears below SD Card in the home screen's right-hand column. It lists recognized Pokemon GBA/NDS ROMs recursively in /roms/gba and /roms/nds (standard generation 3–5 game codes, including hacks retaining those codes). The adjacent .sav is associated with a cloud save by matching filename and generation. Conflicting cloud filenames are blocked; nonstandard save formats may be rejected by PKVault.

Entering PKVault lists local games and icons before starting any remote request. Local discovery is persisted separately in /OpenDSi/pkvault-local.v1: only the first visit scans ROM folders, and subsequent visits reuse this list even after restarting. An empty catalog is valid. Y / Refresh rescans local folders before refreshing remote saves; cancelled or failed discovery retains the previous list. Local save contents are still checked against the cached remote hashes, so playing a known game can change its sync badge without rediscovering ROMs. Each row shows the ROM's internal title, its filename including extension, and sync status. NDS icons come from the ROM banner; GBA currently uses a generic icon and the header title. Slot-1 is always the first entry and displays slot-1 instead of a filename. Its initial implementation supports only read-only HeartGold cartridge backup; upload of a fresh verified backup is available; cartridge restore remains disabled.

The first successful remote check runs in the background with progress on the top screen. It compares byte count and CRC32, then persists a URL-scoped snapshot in /OpenDSi/pkvault-remote.v1. Later visits only recheck local files against that snapshot, without accessing the server. Y or Refresh explicitly updates both local discovery and remote hashes. The current PKVault API provides no hash field, so the first/manual refresh must read remote save bytes to calculate them. This does not replace any local save. Navigation stays available during checking; transfers wait for checking to finish. Before a successful check, cloud state remains unknown. Downloads update the selected snapshot without refreshing the full catalog.

Select a game: upload local save or download cloud save, with explicit direction confirmation. Download uses a complete temporary file, fsync, an adjacent numbered .pkv-N.bak of the previous local save, and a rollback if replacement fails. Content type and supported save size are checked before replacement. Any stale GBA save journal is invalidated after successful replacement. PKVault rejects sync while it has unsaved actions; finish those edits first.

Tested with a local HTTP fixture server: chunked responses, multipart upload, equal/different contents, missing copies, download backup and replacement, cancellation, incomplete download, invalid content type/size, HTTP 403, duplicate names and URL validation. The native host build of the actual client also performed read-only catalog/download requests against the existing PKVault instance. No real saves have been uploaded or replaced during these checks. Hardware validation pending.


## melonDS validation

Wi-Fi connected through melonAP. A PKV_READ_ONLY test build rejects uploads before file or network access. HeartGold and Black were downloaded through the emulator from the existing PKVault instance to its isolated virtual SD. Both reached Synced and their ROM icons displayed green check marks. Server last-write timestamps predate this emulator test; no uploads were performed.

Visual fixes: reset the shared dialog selection overlay when drawing custom PKVault screens; redraw progress inside its own pixel panel; show unverified cloud status as Not checked; dim unavailable transfer actions; shorten the Settings URL preview and download confirmation text. Source guard allows compiling a read-only validation build with XDEF="-DODSI_XLINK -DPKV_READ_ONLY".

## Startup regression fix

Removed automatic recursive PKVault ROM scan from ui_home. The explicit PKVault scan only reads local files and the cached snapshot, holding network quiet mode during SD traversal; it does not wait for Wi-Fi. Home no longer performs this catalog traversal before handling input. Confirmed in melonDS with 1,200 extra dummy ROMs and an unreachable SSID: Settings opened and scrolled while Wi-Fi remained Connecting. ARM7 driver unchanged.


Snapshot checks passed against the isolated fixture server, including persistence across reopening, local checks making zero HTTP requests, and preserving the previous snapshot after a failed refresh. The title/filename/status layout was visually checked in melonDS.


## Slot-1 HeartGold backup (hardware validation pending)

Opening the Slot-1 entry offers Read + backup for game code IPK*. It reads the fixed 512 KiB HeartGold save twice through AUXSPI, compares all bytes, rechecks the cartridge header, rejects uniform blank reads and only then finalizes a new /OpenDSi/backups/slot1/IPKx-NNNN.sav. Existing backups are retained. Failed/cancelled reads remove the partial file. Reads have cartridge-presence checks and deadlines. No write-enable, save programming, erase, status-write or destructive size probing is implemented. The regular transfer API rejects both directions for this entry; a dedicated read-backup-upload API is used instead, and excludes it from local/remote metadata snapshots. Other cartridges appear but have no backup action yet.

The read-only IR/AUXSPI selection sequence references [GodMode9i auxspi.cpp](https://github.com/DS-Homebrew/GodMode9i/blob/master/arm9/source/auxspi.cpp) and [auxspi_core.inc](https://github.com/DS-Homebrew/GodMode9i/blob/master/arm9/source/auxspi_core.inc), by Pokedoc (GPL-2.0-or-later). Existing ROM/banner initialization is unchanged. test_slot1_save.py compiles the actual file-backup algorithm with a simulated hardware reader and checks success, uniqueness, mismatch, empty data, cartridge identity change, read errors and cancellation; this does not validate physical SPI timing. test_pkvault.py also verifies Slot-1 stays first, is not persisted as an SD ROM and cannot trigger a download or use the regular SD transfer API.

The selected game’s full ROM path is wrapped across lines on the top screen; Slot-1 displays slot-1. The bottom list retains the filename beside the ROM title and sync status.


## Slot-1 upload

HeartGold Slot-1 now offers Read + backup to SD and Upload to PKVault. The upload filename always derives from the cartridge banner's game title plus .sav (publisher line removed, title lines joined, filesystem-reserved characters normalized), never a hardcoded game name or numbered backup basename. A confirmation displays the filename and warns that an existing cloud copy will be replaced. The upload action reads the cartridge twice into a new verified SD backup before making any network request. Metadata is checked for duplicate names and generation mismatches, and the backup must still be a 512 KiB file before POST. Backups remain on SD on both success and network failure. No download-to-cartridge or cartridge writing has been added.

The fixture tests cover title-derived naming with different titles, failed/cancelled reads making zero network requests, invalid backup size, unconfirmed replacement, duplicate cloud names, wrong generation, successful multipart upload and retaining the SD backup. Upload tests use only the isolated mock HTTP server, never the user's live PKVault. Physical read/backup was separately confirmed on IPKE: 524288 bytes, matching header CRC and successful two-pass comparison.


## Home shortcut placement

When PKVault integration is enabled, the SD Card tile's original 60x98 area is split into two 60x48 buttons with a 2-pixel gap: SD Card above, PKVault below. The clock again occupies the full header. When integration is disabled, SD Card retains its full-height tile. Touch rectangles use the same layout definitions. D-pad down goes from SD Card to PKVault to Settings; up reverses this path. PKVault left/right reaches Slot-1/NDS. Built and visually checked in melonDS, including SD Card/PKVault selection. No upload or hardware install was performed for this layout change.


## Per-game save selection and associations

The SD game list remains local-first and independent of matching remote filenames. Each ROM opens a list containing its own save (or a missing-save placeholder), available local saves for the same base game, and all related remote records. Remote entries show active/duplicate state, trainer/TID, play time, last-write date and full path. ROM hacks remain distinct local entries; a shared base-game code offers related saves for manual selection, not a guarantee of hack save-format compatibility.

Recognized ROM codes map to PKHeX's game versions: Ruby/Sapphire/Emerald/FireRed/LeafGreen, Diamond/Pearl/Platinum/HeartGold/SoulSilver, White/Black/White2/Black2. White cannot match Black or White2. Automatic association requires an unambiguous compatible active record (or an existing association/exact name); multiple local variants or remote choices require selection. A successful selected download persists the per-ROM association in the existing URL-scoped snapshot. Remote metadata including inactive duplicates is cached in /OpenDSi/pkvault-catalog.v1. Existing installs without this new catalog prompt for manual Refresh; they do not silently restart automatic refreshes.

Download installs the selected active save at the adjacent local ROM basename with .sav. Neither ROM nor server files are renamed. The selection is rechecked against fresh server metadata before downloading; changed active copies require Refresh/reselection. Inactive duplicates sharing the same server ID are displayed but cannot be fetched independently through the current API, so the user is directed to activate the desired copy in PKVault. Existing local saves receive numbered backups, incomplete downloads are discarded and failed operations preserve the previous association.

Selecting a local save uploads using its own ROM-adjacent filename as the destination name, regardless of an earlier download association. Conflicting game versions or ambiguous filenames are blocked. Zero-length, unsupported-size and uniform all-zero/all-FF saves are rejected before upload. The PKVault server retains ownership of its active-copy strategy. After POST, the client reloads metadata and hashes the actual active remote copy before displaying Synced; it can instead show Out of sync or Unknown if another copy remains active or the follow-up check fails. A successful POST followed by a failed check remains a successful upload and asks for manual Refresh rather than encouraging another POST. Slot-1 still reads and backs up HeartGold before upload; no cartridge writing was added.

FAT cache replacement now uses completed temporary files plus a recoverable .old copy because FAT rename cannot replace an existing destination. Cache readers recover .old files left by an interrupted replacement. The new association tests simulate this FAT restriction and verify crash-window recovery, no-request cached reopen, persistent selection, mismatched names, version separation, duplicate handling, stale-choice refusal, failed refresh preservation, active-copy strategies after upload and blank-save rejection. Existing HTTP/backup and Slot-1 backup suites also pass.

Live read-only host check: Pokemon White Version.nds resolved version 20 to server save 736786426, Pokemon White.sav, with six metadata records including the HeartGold duplicate. melonDS validation used PKV_READ_ONLY: manual Refresh succeeded after the FAT cache fix; local/remote/duplicate UI, trainer, playtime and destination naming were checked. A live emulator download was interrupted and rejected; the next connection was refused. This emulator networking limitation remains to be checked on hardware. No live uploads were performed; upload strategies were tested only against the isolated mock server. This candidate is built but not installed or published.
