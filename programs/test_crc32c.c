/*-
 * SPDX-License-Identifier: BSD-3-Clause
 *
 * Copyright (c) 2026 KyL0N
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 * 1. Redistributions of source code must retain the above copyright
 *    notice, this list of conditions and the following disclaimer.
 * 2. Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in the
 *    documentation and/or other materials provided with the distribution.
 *
 * THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS
 * ``AS IS'' AND ANY EXPRESS OR IMPLIED WARRANTIES ARE DISCLAIMED.
 */

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include <usrsctp.h>

static uint32_t
reference_crc32c(const unsigned char *buffer, size_t length)
{
	uint32_t crc32c = 0xffffffff;
	size_t i;
	unsigned int bit;

	for (i = 0; i < length; i++) {
		crc32c ^= buffer[i];
		for (bit = 0; bit < 8; bit++) {
			crc32c = (crc32c >> 1) ^
			    (0x82f63b78U & (uint32_t) (-(int32_t) (crc32c & 1U)));
		}
	}
	return (~crc32c);
}

static int
run_benchmark(const unsigned char *data)
{
	const size_t packet_length = 1200;
	const unsigned int iterations = 1000000;
	volatile uint32_t checksum = 0;
	clock_t started, finished;
	unsigned int i;
	double cpu_seconds, mib_per_second;

	started = clock();
	for (i = 0; i < iterations; i++) {
		checksum ^= usrsctp_crc32c((void *) data, packet_length);
	}
	finished = clock();
	if ((started == (clock_t) -1) || (finished == (clock_t) -1) ||
	    (finished <= started)) {
		fprintf(stderr, "Unable to measure CRC32C benchmark CPU time\n");
		return (EXIT_FAILURE);
	}
	cpu_seconds = (double) (finished - started) / CLOCKS_PER_SEC;
	mib_per_second = ((double) packet_length * iterations) /
	    (1024.0 * 1024.0 * cpu_seconds);
	printf("CRC32C benchmark: %.3f CPU seconds, %.1f MiB/s, checksum=%08x\n",
	       cpu_seconds, mib_per_second, checksum);
	return (EXIT_SUCCESS);
}

int
main(int argc, char **argv)
{
	unsigned char data[2056];
	unsigned int offset;
	size_t i, length;
	uint32_t expected, actual;
	int implementation;

	for (i = 0; i < sizeof(data); i++) {
		data[i] = (unsigned char) ((i * 37U) ^ (i >> 1));
	}
	for (offset = 0; offset < 8; offset++) {
		for (length = 0; length <= 2048; length++) {
			expected = reference_crc32c(data + offset, length);
			actual = usrsctp_crc32c(data + offset, length);
			if (actual != expected) {
				fprintf(stderr,
				        "CRC32C mismatch: offset=%u length=%zu actual=%08x expected=%08x\n",
				        offset, length, actual, expected);
				return (EXIT_FAILURE);
			}
		}
	}
	implementation = usrsctp_get_crc32c_implementation();
	if ((implementation != USRSCTP_CRC32C_SOFTWARE) &&
	    (implementation != USRSCTP_CRC32C_ARM64)) {
		fprintf(stderr, "Unexpected CRC32C implementation: %d\n", implementation);
		return (EXIT_FAILURE);
	}
	printf("CRC32C implementation: %s\n",
	       implementation == USRSCTP_CRC32C_ARM64 ? "arm64" : "software");
	if ((argc == 2) && (strcmp(argv[1], "--benchmark") == 0)) {
		return (run_benchmark(data));
	}
	if (argc != 1) {
		fprintf(stderr, "Usage: %s [--benchmark]\n", argv[0]);
		return (EXIT_FAILURE);
	}
	return (EXIT_SUCCESS);
}
