#!/bin/bash
# Runs `docker build` with the given arguments, retrying when the failure
# looks like a transient registry / network problem (e.g. a 429 or 5xx from
# a registry's token endpoint). Genuine build failures are not retried.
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

log_file="$(mktemp)"
trap 'rm -f "${log_file}"' EXIT

attempt=1
while true; do
  docker build "$@" 2>&1 | tee "${log_file}"
  rc=${PIPESTATUS[0]}
  if [ "${rc}" -eq 0 ]; then
    exit 0
  fi

  if ! grep -Eq "${transient_patterns}" "${log_file}"; then
    echo "docker build failed (exit code ${rc}) with a non-transient error; not retrying."
    exit "${rc}"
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
