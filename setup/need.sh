#!/bin/bash
# need.sh docker|sdk|node|uv|vm ... : is this on this computer? Says what is missing and where to get it.
# The Makefiles call it first, so that nobody has to guess from an error further on.
missing=
say() { printf 'Missing: %s\n  %s\n' "$1" "$2" >&2; missing=1; }
has() { command -v "$1" >/dev/null 2>&1; }
docker_runs() { has docker && docker info >/dev/null 2>&1; }
for what; do
    case "$what" in
        docker) if ! has docker; then say "Docker" "https://docs.docker.com/get-started/get-docker/"
                elif ! docker_runs; then say "a running Docker" "Docker is installed but does not answer. Start it, and check with: docker info"; fi ;;
        sdk) ! docker_runs || docker image inspect remarkable-vm-sdk >/dev/null 2>&1 || say "reMarkable's SDK (the image remarkable-vm-sdk)" "cd vm && make setup" ;;
        node) has node || say "Node.js" "https://nodejs.org/en/download" ;;
        uv) has uv || say "uv" "https://docs.astral.sh/uv/getting-started/installation/" ;;
        vm) ! docker_runs || [ "$(docker inspect -f '{{.State.Running}}' "${VM:-rmspike-tablet-1}" 2>/dev/null)" = true ] ||
                say "the throwaway virtual tablet (${VM:-rmspike-tablet-1})" "cd vm && make setup && docker compose -p rmspike up -d --wait" ;;
        *) say "$what" "need.sh does not know this one" ;;
    esac
done
[ -z "$missing" ]
