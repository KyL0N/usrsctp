/*-
 * SPDX-License-Identifier: BSD-3-Clause
 *
 * Copyright (c) 2026 KyL0N
 */

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if !defined(_WIN32)
#include <arpa/inet.h>
#endif

#include <usrsctp.h>

#if defined(_MSC_VER)
#pragma pack(push, 1)
#define TEST_PACKED
#else
#define TEST_PACKED __attribute__((packed))
#endif

struct test_sack_packet {
	uint16_t source_port;
	uint16_t destination_port;
	uint32_t verification_tag;
	uint32_t checksum;
	uint8_t chunk_type;
	uint8_t chunk_flags;
	uint16_t chunk_length;
	uint32_t cumulative_tsn;
	uint32_t advertised_rwnd;
	uint16_t gap_blocks;
	uint16_t duplicate_tsns;
} TEST_PACKED;

#if defined(_MSC_VER)
#pragma pack(pop)
#endif

static int
discard_output(void *addr, void *buffer, size_t length, uint8_t tos,
               uint8_t set_df)
{
	(void)addr;
	(void)buffer;
	(void)length;
	(void)tos;
	(void)set_df;
	return (0);
}

static void
finish_checksum(struct test_sack_packet *packet)
{
	packet->checksum = 0;
	packet->checksum = usrsctp_crc32c(packet, sizeof(*packet));
}

int
main(void)
{
	struct usrsctp_sender_fast_path_stats stats;
	struct test_sack_packet packet;
	uint32_t checksum;

	usrsctp_init_nothreads(0, discard_output, NULL);
	usrsctp_reset_sender_fast_path_stats();

	memset(&packet, 0, sizeof(packet));
	packet.source_port = htons(5000);
	packet.destination_port = htons(5001);
	packet.verification_tag = htonl(0x12345678U);
	packet.chunk_type = 3; /* SCTP_SELECTIVE_ACK */
	packet.chunk_length = htons(16);
	packet.advertised_rwnd = htonl(256 * 1024U);
	finish_checksum(&packet);
	checksum = packet.checksum;
	usrsctp_conninput((void *)(uintptr_t)1, &packet, sizeof(packet), 0);
	if (packet.checksum != checksum) {
		fprintf(stderr, "SACK input modified caller-owned storage\n");
		return (EXIT_FAILURE);
	}

	packet.chunk_type = 0; /* SCTP_DATA: must retain the copied path. */
	finish_checksum(&packet);
	checksum = packet.checksum;
	usrsctp_conninput((void *)(uintptr_t)1, &packet, sizeof(packet), 0);
	if (packet.checksum != checksum) {
		fprintf(stderr, "DATA input modified caller-owned storage\n");
		return (EXIT_FAILURE);
	}

	usrsctp_get_sender_fast_path_stats(&stats);
	if (stats.version != USRSCTP_SENDER_FAST_PATH_STATS_VERSION) {
		fprintf(stderr, "Unexpected fast-path stats version: %u\n", stats.version);
		return (EXIT_FAILURE);
	}
	if ((stats.features & USRSCTP_SENDER_FAST_PATH_FEATURE_STATS) != 0) {
		uint64_t expected_borrowed, expected_copied;

		expected_borrowed =
		    (stats.features & USRSCTP_SENDER_FAST_PATH_FEATURE_BORROW_SACK) != 0 ? 1 : 0;
		expected_copied = expected_borrowed != 0 ? 1 : 2;
		if ((stats.input_borrowed_sack_packets != expected_borrowed) ||
		    (stats.input_copied_packets != expected_copied)) {
			fprintf(stderr,
			        "Unexpected input paths: borrowed=%llu copied=%llu\n",
			        (unsigned long long)stats.input_borrowed_sack_packets,
			        (unsigned long long)stats.input_copied_packets);
			return (EXIT_FAILURE);
		}
	}
	printf("Sender fast path: features=0x%08x borrowed_sack=%llu copied=%llu\n",
	       stats.features,
	       (unsigned long long)stats.input_borrowed_sack_packets,
	       (unsigned long long)stats.input_copied_packets);
	if (usrsctp_finish() != 0) {
		fprintf(stderr, "usrsctp_finish reported live resources\n");
		return (EXIT_FAILURE);
	}
	return (EXIT_SUCCESS);
}
