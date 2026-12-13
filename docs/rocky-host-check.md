# Rocky Host Update-Check Trial (CPZ Owner)

Short trial guide for testing the opt-in Rocky APT update-check bridge shipped in the new `.deb` on a CardputerZero (CPZ) running Gh0stOS.

## What this bridge does (and does not do)

- **Opt-in, read-only, unprivileged:** `rocky-apt-check.socket` is disabled by default and only performs read-only update checks without root privileges.
- **No APT setup edits:** It does not modify APT sources, keys, or host configuration.
- **No installs inside the launcher:** The launcher only checks status; it never downloads or installs packages. If a newer version is later offered, run the existing exact-version helper from a terminal manually.
- **No reinstall or re-pair:** Upgrading the package in place preserves existing configuration and Hermes pairing.

## Trial steps

1. **Close the app** on the CardputerZero (for example, hold `ESC` for 3 seconds to exit to the launcher).
2. **Download and verify the package** from the release assets (both the `.deb` and its checksum file):
   ```bash
   sha256sum -c <checksum-file>
   ```
   Confirm the `.deb` reports `OK` before installing.
3. **Upgrade the package manually** in place:
   ```bash
   sudo apt install ./<package>.deb
   ```
4. **Reload systemd and enable the opt-in socket:**
   ```bash
   sudo systemctl daemon-reload
   sudo systemctl enable --now rocky-apt-check.socket
   systemctl is-active rocky-apt-check.socket
   ```
   Expected output: `active`.
5. **Test from the Gh0stOS launcher:**
   - Reopen the app from the Gh0stOS launcher.
   - Press `F2` and select **Check for updates**.
   - With an older signed feed, the expected result is **Current**.
   - If it fails instead, record and report the failure detail once (no need to reinstall or re-pair).

## Rollback

To turn the bridge off again:

```bash
sudo systemctl disable --now rocky-apt-check.socket
```
