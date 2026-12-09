# Saves

## Saves

The island lives in `user/device_save/` in the data folder. The launcher's **Saves** page imports from JKSV or
Checkpoint backups (folders or `.zip`, also from a mounted SD card), yuzu and its forks, Ryujinx/Ryubing (Flatpak
installs included), Project Dodo (formerly ACNH Recomp) and other Project Horizons folders; exports in the layout JKSV
and Checkpoint restore on a console; and keeps **save profiles** (`user/profiles/`). Before every import or restore the
current save is backed up to `user/backups/`; a replaced profile copy goes to `user/replaced/`, which is never deleted
automatically. Quit the game before switching profiles, and restart it after an import.
