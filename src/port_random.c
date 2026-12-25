/*
 * Courier port: cryptographically secure random numbers.
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#include <errno.h>

#include <zephyr/kernel.h>
#include <zephyr/random/random.h>

#include <courier/courier_rs.h>

#if defined(CONFIG_ARCH_POSIX) && !defined(CONFIG_COURIER_INSECURE_TEST_RNG)

/* The entropy driver of native_sim is a seeded test generator. The port reads the random
 * numbers of the host instead (port_random_host.c, built in the runner context).
 */
int courier_host_random(uint8_t *buf, size_t len);

int courier_port_random(uint8_t *buf, size_t len)
{
	return courier_host_random(buf, len) == 0 ? 0 : -EIO;
}

#elif defined(CONFIG_COURIER_INSECURE_TEST_RNG)

#warning "CONFIG_COURIER_INSECURE_TEST_RNG: all keys of this build are predictable"

int courier_port_random(uint8_t *buf, size_t len)
{
	sys_rand_get(buf, len);
	return 0;
}

#else

BUILD_ASSERT(IS_ENABLED(CONFIG_CSPRNG_ENABLED),
	     "Courier needs a cryptographically secure random number generator");

/* sys_csrand_get uses the generator that the board selects: the entropy driver itself if it
 * is a DRBG (nRF54L15: CRACEN CTR_DRBG), or a CTR_DRBG seeded from the entropy driver.
 * A failure is reported. The Rust side then resets the device.
 */
int courier_port_random(uint8_t *buf, size_t len)
{
	return sys_csrand_get(buf, len) == 0 ? 0 : -EIO;
}

#endif
