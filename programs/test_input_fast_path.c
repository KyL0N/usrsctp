/*-
 * SPDX-License-Identifier: BSD-3-Clause
 *
 * Copyright (c) 2026 KyL0N
 */

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <netinet/sctp_os.h>
#include <netinet/sctp_crc32.h>
#include <netinet/sctp_header.h>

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
	unsigned char bytes[64], expected_bytes[64], unchanged[64];
	const size_t packet_offset = 7;
	const size_t split = packet_offset + offsetof(struct sctphdr, checksum) + 2;
	const size_t checksum_offset = packet_offset + offsetof(struct sctphdr, checksum);
	struct mbuf *head, *tail;
	uint32_t actual, expected;
	size_t i;

	for (i = 0; i < sizeof(bytes); ++i) {
		bytes[i] = (unsigned char)(i * 37U + 11U);
	}
	memcpy(expected_bytes, bytes, sizeof(bytes));
	memset(expected_bytes + checksum_offset, 0, sizeof(uint32_t));
	memcpy(unchanged, bytes, sizeof(bytes));
	expected = calculate_crc32c(0xffffffff, expected_bytes + packet_offset,
	                            (unsigned int)(sizeof(expected_bytes) - packet_offset));
	expected = sctp_finalize_crc32c(expected);

	mbuf_initialize(NULL);
	head = make_mbuf(bytes, split, 1);
	tail = make_mbuf(bytes + split, sizeof(bytes) - split, 0);
	if ((head == NULL) || (tail == NULL)) {
		m_freem(head);
		m_freem(tail);
		return (EXIT_FAILURE);
	}
	head->m_next = tail;
	head->m_pkthdr.len = (int)sizeof(bytes);
	actual = sctp_calculate_cksum_with_zeroed_checksum(head,
	                                                  (int32_t)packet_offset);
	if (actual != expected) {
		fprintf(stderr, "Checksum mismatch: actual=%08x expected=%08x\n",
		        actual, expected);
		m_freem(head);
		return (EXIT_FAILURE);
	}
	m_copydata(head, 0, (int)sizeof(bytes), (caddr_t)bytes);
	m_freem(head);
	if (memcmp(bytes, unchanged, sizeof(bytes)) != 0) {
		fprintf(stderr, "Read-only checksum calculation modified input\n");
		return (EXIT_FAILURE);
	}
	printf("Input checksum fast path: checksum=%08x input_unchanged=yes\n",
	       actual);
	return (EXIT_SUCCESS);
}
