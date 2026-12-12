#!/usr/bin/env bash
# Clean-only helper to apply the committed Rocky SDK patch to the initialized
# third_party/hermes-gadget-sdk submodule.
#
# Behavior and constraints:
# - Clean-only: refuses to run if the SDK worktree has any modified, staged, or
#   untracked files, and never resets, stashes, or discards local changes.
# - Verifies that third_party/hermes-gadget-sdk is initialized and that its HEAD
#   matches the gitlink commit recorded in the outer repository's HEAD.
# - Validates the patch with `git apply --check --whitespace=error` before
#   applying patches/rocky-sdk.patch inside third_party/hermes-gadget-sdk.
# - Not idempotent on an already-patched tree; reset/clean the SDK worktree
#   manually before re-running.

set -euo pipefail

SCRIPT_DIR="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd -P)"
ROOT_DIR="$(cd -- "${SCRIPT_DIR}/.." && pwd -P)"

SDK_REL="third_party/hermes-gadget-sdk"
SDK_DIR="${ROOT_DIR}/${SDK_REL}"
PATCH_REL="patches/rocky-sdk.patch"
PATCH_FILE="${ROOT_DIR}/${PATCH_REL}"

if [[ ! -f "${PATCH_FILE}" ]]; then
  echo "error: patch file not found at ${PATCH_REL}" >&2
  exit 1
fi

if [[ ! -d "${SDK_DIR}" || ! -e "${SDK_DIR}/.git" ]]; then
  echo "error: SDK submodule at ${SDK_REL} is not initialized." >&2
  echo "Initialize it first with: git submodule update --init ${SDK_REL}" >&2
  exit 1
fi

SDK_TOPLEVEL="$(git -C "${SDK_DIR}" rev-parse --show-toplevel)"
SDK_REALPATH="$(cd -- "${SDK_DIR}" && pwd -P)"
if [[ "${SDK_TOPLEVEL}" != "${SDK_REALPATH}" ]]; then
  echo "error: ${SDK_REL} is not an initialized git worktree." >&2
  exit 1
fi

GITLINK_ENTRY="$(git -C "${ROOT_DIR}" ls-tree HEAD -- "${SDK_REL}")"
if [[ -z "${GITLINK_ENTRY}" ]]; then
  echo "error: ${SDK_REL} is not present in outer repository HEAD." >&2
  exit 1
fi

read -r GITLINK_MODE GITLINK_TYPE EXPECTED_SHA _ <<< "${GITLINK_ENTRY}"
if [[ "${GITLINK_MODE}" != "160000" || "${GITLINK_TYPE}" != "commit" ]]; then
  echo "error: ${SDK_REL} in outer HEAD is not a gitlink (found ${GITLINK_MODE} ${GITLINK_TYPE})." >&2
  exit 1
fi

ACTUAL_SHA="$(git -C "${SDK_DIR}" rev-parse HEAD)"
if [[ "${ACTUAL_SHA}" != "${EXPECTED_SHA}" ]]; then
  echo "error: ${SDK_REL} HEAD (${ACTUAL_SHA}) does not match outer HEAD gitlink (${EXPECTED_SHA})." >&2
  exit 1
fi

if [[ -n "$(git -C "${SDK_DIR}" status --porcelain)" ]]; then
  echo "error: ${SDK_REL} is not clean (modified, staged, or untracked files present)." >&2
  echo "This is a clean-only helper; reset and clean ${SDK_REL} before re-applying." >&2
  exit 1
fi

git -C "${SDK_DIR}" apply --check --whitespace=error "${PATCH_FILE}"
git -C "${SDK_DIR}" apply "${PATCH_FILE}"

echo "Applied ${PATCH_REL} cleanly to ${SDK_REL} (${ACTUAL_SHA})."
