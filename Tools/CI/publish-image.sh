#!/usr/bin/env bash
# Copyright (c) 2026 Charles Smith
# Distributed under the MIT license. See the LICENSE file in the project root for more information.
#
# Build the Linux CI image on the Forgejo server and publish it to its container registry. Run before pushing a
# workflow change that names a new image tag.
set -euo pipefail

cd "$(dirname "$0")/../.."

readonly host=${PRIMAL_CI_HOST:-dev}
readonly port=${PRIMAL_CI_REGISTRY_PORT:-3000}
dry_run=false
if [[ ${1:-} == --dry-run ]]; then
    dry_run=true
elif (($# > 0)); then
    printf 'Usage: %s [--dry-run]\n' "$0" >&2
    exit 2
fi

mapfile -t images < <(sed -nE 's/^[[:space:]]*image:[[:space:]]*([^[:space:]]+).*$/\1/p' .forgejo/workflows/linux.yml | sort -u)
if ((${#images[@]} != 1)); then
    printf 'linux.yml names %s different images; expected exactly one\n' "${#images[@]}" >&2
    exit 1
fi

readonly image=${images[0]}
readonly local_image="localhost:${port}/${image#*/}"

run() {
    printf '+ %s\n' "$*"
    if [[ $dry_run == false ]]; then
        "$@"
    fi
}

printf 'Image: %s\nServer: %s (registry at localhost:%s)\n\n' "$image" "$host" "$port"
printf '+ ssh %s docker build -t %s - < Tools/CI/Dockerfile\n' "$host" "$image"
if [[ $dry_run == false ]]; then
    ssh "$host" docker build -t "$image" - < Tools/CI/Dockerfile
fi

run ssh "$host" docker tag "$image" "$local_image"
if ! run ssh "$host" docker push "$local_image"; then
    printf '\nThe push failed. Log in to the registry using a Forgejo token with package read/write access.\n'
    run ssh -t "$host" docker login "localhost:${port}"
    run ssh "$host" docker push "$local_image"
fi
run ssh "$host" docker rmi "$local_image"

if [[ $dry_run == true ]]; then
    printf '\nDry run: nothing was built or pushed.\n'
elif docker manifest inspect "$image" >/dev/null 2>&1; then
    printf 'Published: %s can be pulled.\n' "$image"
else
    printf 'Published to the server; verify that the package is visible to the CI runner: %s\n' "$image"
fi