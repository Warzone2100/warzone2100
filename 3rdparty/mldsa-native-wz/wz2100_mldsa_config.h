/*
 * Copyright (c) The mldsa-native project authors
 * SPDX-License-Identifier: Apache-2.0 OR ISC OR MIT
 */

/* Warzone 2100's mldsa-native configuration: ML-DSA-65 only, the portable C backend, and randomness from
 * libsodium. The options left out keep the defaults described in mldsa-native/mldsa/mldsa_native_config.h. */

#ifndef WZ2100_MLDSA_CONFIG_H
#define WZ2100_MLDSA_CONFIG_H

#define MLD_CONFIG_PARAMETER_SET 65
#define MLD_CONFIG_NAMESPACE_PREFIX wz2100_mldsa
/* (mldsa/mldsa_native.c builds the whole library as one unit) */
#define MLD_CONFIG_INTERNAL_API_QUALIFIER static

#define MLD_CONFIG_CUSTOM_RANDOMBYTES
#if defined(MLD_BUILD_INTERNAL) && !defined(__ASSEMBLER__)
#include <stdint.h>
#include <sodium.h>
#include "src/sys.h"
static MLD_INLINE int mld_randombytes(uint8_t *ptr, size_t len)
{
	randombytes_buf(ptr, len);
	return 0;
}
#endif

#endif /* WZ2100_MLDSA_CONFIG_H */
