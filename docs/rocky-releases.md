# Rocky Releases Runbook

Short operational runbook for syncing upstream, building, releasing, and bootstrapping Rocky builds on Cardputer Zero (CPZ).

## 1. Upstream Sync & Branching

- The repository owner manually syncs the fork's `main` branch with upstream.
- Maintainers pull upstream changes into `rocky-ui` and **never push directly to `main`**:
  ```bash
  git fetch origin
  git checkout rocky-ui
  git merge origin/main
  ```

## 2. Local SDK Patch

- Start from a clean recursive checkout (`git submodule update --init --recursive` or `git clone --recursive`).
- Apply the committed SDK overlay patch locally:
  ```bash
  bash tools/apply-rocky-sdk.sh
  ```
- Any future upstream SDK bump requires revalidating and rebasing the overlay patch before cutting a release.

## 3. Build Verification & Release Tagging

1. Push `rocky-ui` and wait for the GitHub branch build smoke check to pass.
2. Only tag verified `rocky-ui` commits. Use the `rocky-v<upstream>+rocky<N>` format, for example:
   ```bash
   git tag rocky-v0.1.5+rocky2
   git push origin rocky-v0.1.5+rocky2
   ```
3. Pushing the tag triggers the prerelease workflow, publishing the `arm64` `.deb` package and `SHA256SUMS`.

## 4. First CPZ Bootstrap

Install the downloaded `.deb` over SSH without wiping existing device pairing:

```bash
scp <rocky-arm64>.deb <user>@<cpz-host>:/tmp/
ssh <user>@<cpz-host> "sudo apt install -y /tmp/<rocky-arm64>.deb"
```

After installation:
- Confirm existing pairing is preserved.
- Launch Rocky and hold `Space`.

## 5. Future Automated Updates (Not Yet Enabled)

- A signed APT feed, narrow privileged update helper, and in-app **Settings → Check for updates** flow are **not enabled**.
- Prerequisites before enabling:
  - Complete a real on-device install test.
  - Complete a two-tag on-device upgrade trial.
- Security constraints:
  - No GitHub credentials stored on the device.
  - No unrestricted `sudo` granted to the app or update path.
