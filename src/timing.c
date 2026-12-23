#include "timing.h"
#include <time.h>

uint64_t wb_monotonic_us(void)
{
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (uint64_t)ts.tv_sec * 1000000ULL + (uint64_t)(ts.tv_nsec / 1000);
}

uint64_t wb_monotonic_to_utc_us(uint64_t capture_mono_us)
{
	struct timespec rt, mono;
	
	clock_gettime(CLOCK_REALTIME, &rt);
	clock_gettime(CLOCK_MONOTONIC, &mono);

	uint64_t current_rt_us = (uint64_t)rt.tv_sec * 1000000ULL + (uint64_t)(rt.tv_nsec / 1000);
	uint64_t current_mono_us = (uint64_t)mono.tv_sec * 1000000ULL + (uint64_t)(mono.tv_nsec / 1000);

	return capture_mono_us + (current_rt_us - current_mono_us);
}
