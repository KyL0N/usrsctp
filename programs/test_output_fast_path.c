/*-
 * SPDX-License-Identifier: BSD-3-Clause
 *
 * Copyright (c) 2026 KyL0N
 */

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <netinet/sctp_os.h>
#include <user_fast_path.h>

static const unsigned char *expected_data;
static size_t expected_length;

static int
verify_output(void *addr, void *buffer, size_t length, uint8_t tos,
              uint8_t set_df)
{
	(void)addr;
	(void)tos;
	(void)set_df;
	if ((length != expected_length) ||
	    (memcmp(buffer, expected_data, expected_length) != 0)) {
		return (EINVAL);
	}
	return (0);
}

static struct mbuf *
make_mbuf(const unsigned char *data, size_t length, int packet_header)
{
	struct mbuf *m;

	m = packet_header ? m_gethdr(M_NOWAIT, MT_DATA) :
	                    m_get(M_NOWAIT, MT_DATA);
	if ((m == NULL) || (length > (size_t)M_SIZE(m))) {
		if (m != NULL) {
			m_freem(m);
		}
		return (NULL);
	}
	memcpy(m->m_data, data, length);
	m->m_len = (int)length;
	if (packet_header) {
		m->m_pkthdr.len = (int)length;
	}
	return (m);
}

int
main(void)
{
	static const unsigned char direct_data[] = "one contiguous mbuf";
	static const unsigned char chained_data[] = "two mbufs are flattened";
	struct usrsctp_sender_fast_path_stats stats;
	struct mbuf *head, *tail;
	int result;

	mbuf_initialize(NULL);
	usrsctp_reset_sender_fast_path_stats();

	head = make_mbuf(direct_data, sizeof(direct_data), 1);
	if (head == NULL) {
		return (EXIT_FAILURE);
	}
	expected_data = direct_data;
	expected_length = sizeof(direct_data);
	result = sctp_userspace_conn_output_mbuf(head, expected_length,
	                                         verify_output, NULL, 0, 0);
	m_freem(head);
	if (result != 0) {
		fprintf(stderr, "Direct output verification failed: %d\n", result);
		return (EXIT_FAILURE);
	}

	head = make_mbuf(chained_data, 9, 1);
	tail = make_mbuf(chained_data + 9, sizeof(chained_data) - 9, 0);
	if ((head == NULL) || (tail == NULL)) {
		m_freem(head);
		m_freem(tail);
		return (EXIT_FAILURE);
	}
	head->m_next = tail;
	head->m_pkthdr.len = (int)sizeof(chained_data);
	expected_data = chained_data;
	expected_length = sizeof(chained_data);
	result = sctp_userspace_conn_output_mbuf(head, expected_length,
	                                         verify_output, NULL, 0, 0);
	m_freem(head);
	if (result != 0) {
		fprintf(stderr, "Chained output verification failed: %d\n", result);
		return (EXIT_FAILURE);
	}

	usrsctp_get_sender_fast_path_stats(&stats);
	if ((stats.features & USRSCTP_SENDER_FAST_PATH_FEATURE_STATS) != 0) {
		if (stats.output_direct_packets != 1) {
			fprintf(stderr, "Expected one direct output, got %llu\n",
			        (unsigned long long)stats.output_direct_packets);
			return (EXIT_FAILURE);
		}
		if ((stats.features & USRSCTP_SENDER_FAST_PATH_FEATURE_OUTPUT_SCRATCH) != 0) {
			if ((stats.output_scratch_packets != 1) ||
			    (stats.output_heap_packets != 0)) {
				fprintf(stderr,
				        "Expected scratch flattening, got scratch=%llu heap=%llu\n",
				        (unsigned long long)stats.output_scratch_packets,
				        (unsigned long long)stats.output_heap_packets);
				return (EXIT_FAILURE);
			}
		} else if ((stats.output_scratch_packets != 0) ||
		           (stats.output_heap_packets != 1)) {
			fprintf(stderr,
			        "Expected heap flattening, got scratch=%llu heap=%llu\n",
			        (unsigned long long)stats.output_scratch_packets,
			        (unsigned long long)stats.output_heap_packets);
			return (EXIT_FAILURE);
		}
	}
	printf("Output fast path: features=0x%08x direct=%llu scratch=%llu heap=%llu\n",
	       stats.features,
	       (unsigned long long)stats.output_direct_packets,
	       (unsigned long long)stats.output_scratch_packets,
	       (unsigned long long)stats.output_heap_packets);
	return (EXIT_SUCCESS);
}
