#include "timing.h"

#include <time.h>

uint64_t wb_monotonic_us(void)
{
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (uint64_t)ts.tv_sec * 1000000ULL +
	       (uint64_t)(ts.tv_nsec / 1000);
}

uint64_t wb_monotonic_to_utc_us(uint64_t mono_us)
{
	struct timespec realtime;
	struct timespec monotonic;
	uint64_t utc_now_us;
	uint64_t mono_now_us;
	uint64_t elapsed_us;

	if (mono_us == 0)
		return 0;

	if (clock_gettime(CLOCK_REALTIME, &realtime) != 0 ||
	    clock_gettime(CLOCK_MONOTONIC, &monotonic) != 0)
		return 0;

	utc_now_us = (uint64_t)realtime.tv_sec * 1000000ULL +
		(uint64_t)(realtime.tv_nsec / 1000);

	mono_now_us = (uint64_t)monotonic.tv_sec * 1000000ULL +
		(uint64_t)(monotonic.tv_nsec / 1000);

	if (mono_us > mono_now_us)
		return 0;
		
	elapsed_us = mono_now_us - mono_us;
	return utc_now_us >= elapsed_us ? utc_now_us - elapsed_us : 0;
}
