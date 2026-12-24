#!/bin/bash
# Runs `docker build` with the given arguments, retrying when the failure
# looks like a transient registry / network problem (e.g. a 429 or 5xx from
# a registry's token endpoint). Genuine build failures are not retried.
#
# If the Dockerfile's base image has a known equivalent on another registry
# (see `fallback_image` below), each attempt that fails this way is immediately
# repeated using that image, before waiting.
#
# On GitHub Actions, this also configures the Docker daemon to pull Docker Hub
# images via Google's mirror. (Docker itself falls back to Docker Hub if the
# mirror doesn't have an image, or fails. Other registries are not affected.)
#
# Usage: docker_build_retry.sh <docker build args...>
#
# Optional environment variables:
#   WZ_DOCKER_BUILD_ATTEMPTS (default: 3)
#   WZ_DOCKER_BUILD_RETRY_DELAY (seconds before the first retry, doubled each time; default: 30)

set -u

attempts="${WZ_DOCKER_BUILD_ATTEMPTS:-3}"
delay="${WZ_DOCKER_BUILD_RETRY_DELAY:-30}"

# Patterns that indicate a transient registry / network failure
transient_patterns='failed to authorize|failed to fetch oauth token|failed to resolve source metadata|failed to do request|toomanyrequests|429 Too Many Requests|50[0-4] (Internal Server Error|Bad Gateway|Service Unavailable|Gateway Timeout)|TLS handshake timeout|i/o timeout|connection reset by peer|net/http: request canceled'

# Outputs the equivalent of a base image on another registry (or nothing, if there isn't one)
fallback_image() {
  case "$1" in
    ubuntu:*)                      echo "public.ecr.aws/ubuntu/ubuntu:${1##*:}" ;;
    alpine:*)                      echo "public.ecr.aws/docker/library/alpine:${1##*:}" ;;
    quay.io/fedora/fedora:*)       echo "docker.io/library/fedora:${1##*:}" ;;
    ghcr.io/archlinux/archlinux:*) echo "docker.io/library/archlinux:${1##*:}" ;;
  esac
}

# Configures the Docker daemon to try a mirror before Docker Hub
configure_dockerhub_mirror() {
  local mirror="https://mirror.gcr.io"
  local config_file="/etc/docker/daemon.json"
  local config="{}"
  if [ -s "${config_file}" ]; then
    config="$(sudo cat "${config_file}")" || return 1
  fi
  # Add to any existing configuration, instead of replacing it
  config="$(jq --arg mirror "${mirror}" '."registry-mirrors" += [$mirror]' <<< "${config}")" || return 1
  sudo tee "${config_file}" <<< "${config}" > /dev/null || return 1
  sudo systemctl reload docker || return 1
  # The reload is asynchronous
  for _ in 1 2 3 4 5 6 7 8 9 10; do
    docker_hub_mirror_configured && return 0
    sleep 1
  done
  return 1
}

docker_hub_mirror_configured() {
  docker info --format '{{json .RegistryConfig.Mirrors}}' | grep -q 'mirror\.gcr\.io'
}

if [ "${GITHUB_ACTIONS:-}" == "true" ] && ! docker_hub_mirror_configured; then
  configure_dockerhub_mirror || echo "::warning ::Failed to configure Docker Hub mirror; continuing without it."
fi

# Find the Dockerfile in the `docker build` arguments, and the base image it uses
dockerfile="Dockerfile"
prev_arg=""
for arg in "$@"; do
  case "${prev_arg}" in
    -f|--file) dockerfile="${arg}" ;;
  esac
  case "${arg}" in
    --file=*) dockerfile="${arg#--file=}" ;;
  esac
  prev_arg="${arg}"
done
base_image="$(awk 'toupper($1) == "FROM" { print ($2 ~ /^--/) ? $3 : $2; exit }' "${dockerfile}")"
fallback="$(fallback_image "${base_image}")"

log_file="$(mktemp)"
trap 'rm -f "${log_file}"' EXIT

# Runs `docker build`, exiting the script on success or on a non-transient error
try_build() {
  docker build "$@" 2>&1 | tee "${log_file}"
  rc=${PIPESTATUS[0]}
  if [ "${rc}" -eq 0 ]; then
    exit 0
  fi

  if ! grep -Eq "${transient_patterns}" "${log_file}"; then
    echo "docker build failed (exit code ${rc}) with a non-transient error; not retrying."
    exit "${rc}"
  fi
}

attempt=1
while true; do
  try_build "$@"

  if [ -n "${fallback}" ]; then
    echo "::warning ::docker build hit a registry / network error (attempt ${attempt}/${attempts}); trying ${fallback} instead of ${base_image}..."
    # Overrides what the Dockerfile's `FROM ${base_image}` resolves to
    try_build --build-context "${base_image}=docker-image://${fallback}" "$@"
  fi

  if [ "${attempt}" -ge "${attempts}" ]; then
    echo "::error ::docker build failed with a registry / network error after ${attempt} attempt(s)."
    exit "${rc}"
  fi

  echo "::warning ::docker build hit a registry / network error (attempt ${attempt}/${attempts}); retrying in ${delay}s..."
  sleep "${delay}"
  attempt=$((attempt + 1))
  delay=$((delay * 2))
done
