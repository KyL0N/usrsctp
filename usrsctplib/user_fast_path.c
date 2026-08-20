/*-
 * SPDX-License-Identifier: BSD-3-Clause
 *
 * Copyright (c) 2026 KyL0N
 */

#include <errno.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>

#include "user_fast_path.h"
#include "user_mbuf.h"

#if defined(_MSC_VER)
#define SCTP_THREAD_LOCAL __declspec(thread)
#else
#define SCTP_THREAD_LOCAL __thread
#endif

#if defined(SCTP_AF_CONN_OUTPUT_SCRATCH)
#if SCTP_AF_CONN_OUTPUT_SCRATCH_SIZE < 1
#error "SCTP_AF_CONN_OUTPUT_SCRATCH_SIZE must be positive"
#endif
struct sctp_output_scratch {
	int in_use;
	unsigned char bytes[SCTP_AF_CONN_OUTPUT_SCRATCH_SIZE];
};
static SCTP_THREAD_LOCAL struct sctp_output_scratch output_scratch;
#endif

#if defined(SCTP_FAST_PATH_STATS)
static struct usrsctp_sender_fast_path_stats fast_path_stats;

#if defined(_WIN32)
#define SCTP_STATS_ADD(field, value) \
	(void)InterlockedExchangeAdd64((volatile LONG64 *)&fast_path_stats.field, (LONG64)(value))
#define SCTP_STATS_LOAD(field) \
	((uint64_t)InterlockedExchangeAdd64((volatile LONG64 *)&fast_path_stats.field, 0))
#define SCTP_STATS_CLEAR(field) \
	(void)InterlockedExchange64((volatile LONG64 *)&fast_path_stats.field, 0)
#else
#define SCTP_STATS_ADD(field, value) \
	(void)__sync_fetch_and_add(&fast_path_stats.field, (uint64_t)(value))
#define SCTP_STATS_LOAD(field) \
	((uint64_t)__sync_fetch_and_add(&fast_path_stats.field, 0))
#define SCTP_STATS_CLEAR(field) \
	(void)__sync_lock_test_and_set(&fast_path_stats.field, 0)
#endif

void
sctp_fast_path_record_output(unsigned int path, size_t length)
{
	switch (path) {
	case SCTP_FAST_PATH_OUTPUT_DIRECT:
		SCTP_STATS_ADD(output_direct_packets, 1);
		SCTP_STATS_ADD(output_direct_bytes, length);
		break;
	case SCTP_FAST_PATH_OUTPUT_SCRATCH:
		SCTP_STATS_ADD(output_scratch_packets, 1);
		SCTP_STATS_ADD(output_scratch_bytes, length);
		break;
	default:
		SCTP_STATS_ADD(output_heap_packets, 1);
		SCTP_STATS_ADD(output_heap_bytes, length);
		break;
	}
}

void
sctp_fast_path_record_input(int borrowed_sack, size_t length)
{
	if (borrowed_sack) {
		SCTP_STATS_ADD(input_borrowed_sack_packets, 1);
		SCTP_STATS_ADD(input_borrowed_sack_bytes, length);
	} else {
		SCTP_STATS_ADD(input_copied_packets, 1);
		SCTP_STATS_ADD(input_copied_bytes, length);
	}
}

void
sctp_fast_path_record_deferred_send(void)
{
	SCTP_STATS_ADD(deferred_send_calls, 1);
}

void
sctp_fast_path_record_flush(void)
{
	SCTP_STATS_ADD(flush_calls, 1);
}
#endif

int
sctp_userspace_conn_output_mbuf(struct mbuf *m, size_t length,
                                sctp_conn_output_t output, void *addr,
                                uint8_t tos, uint8_t set_df)
{
	void *buffer;
	int result;
	int heap_buffer;

	if ((m == NULL) || (output == NULL)) {
		return (EINVAL);
	}
	if (length > INT_MAX) {
		return (EINVAL);
	}
	if ((m->m_next == NULL) && ((size_t)m->m_len == length)) {
		sctp_fast_path_record_output(SCTP_FAST_PATH_OUTPUT_DIRECT, length);
		return (output(addr, m->m_data, length, tos, set_df));
	}

	heap_buffer = 0;
#if defined(SCTP_AF_CONN_OUTPUT_SCRATCH)
	if (!output_scratch.in_use &&
	    (length <= (size_t)SCTP_AF_CONN_OUTPUT_SCRATCH_SIZE)) {
		output_scratch.in_use = 1;
		buffer = output_scratch.bytes;
		sctp_fast_path_record_output(SCTP_FAST_PATH_OUTPUT_SCRATCH, length);
	} else
#endif
	{
		buffer = malloc(length);
		if (buffer == NULL) {
			return (ENOMEM);
		}
		heap_buffer = 1;
		sctp_fast_path_record_output(SCTP_FAST_PATH_OUTPUT_HEAP, length);
	}

	m_copydata(m, 0, (int)length, buffer);
	result = output(addr, buffer, length, tos, set_df);
	if (heap_buffer) {
		free(buffer);
	}
#if defined(SCTP_AF_CONN_OUTPUT_SCRATCH)
	else {
		output_scratch.in_use = 0;
	}
#endif
	return (result);
}

void
usrsctp_get_sender_fast_path_stats(struct usrsctp_sender_fast_path_stats *stats)
{
	if (stats == NULL) {
		return;
	}
	memset(stats, 0, sizeof(*stats));
	stats->version = USRSCTP_SENDER_FAST_PATH_STATS_VERSION;
#if defined(SCTP_AF_CONN_OUTPUT_SCRATCH)
	stats->features |= USRSCTP_SENDER_FAST_PATH_FEATURE_OUTPUT_SCRATCH;
#endif
#if defined(SCTP_BORROW_SACK_INPUT)
	stats->features |= USRSCTP_SENDER_FAST_PATH_FEATURE_BORROW_SACK;
#endif
#if defined(SCTP_FAST_PATH_STATS)
	stats->features |= USRSCTP_SENDER_FAST_PATH_FEATURE_STATS;
	stats->output_direct_packets = SCTP_STATS_LOAD(output_direct_packets);
	stats->output_direct_bytes = SCTP_STATS_LOAD(output_direct_bytes);
	stats->output_scratch_packets = SCTP_STATS_LOAD(output_scratch_packets);
	stats->output_scratch_bytes = SCTP_STATS_LOAD(output_scratch_bytes);
	stats->output_heap_packets = SCTP_STATS_LOAD(output_heap_packets);
	stats->output_heap_bytes = SCTP_STATS_LOAD(output_heap_bytes);
	stats->input_borrowed_sack_packets = SCTP_STATS_LOAD(input_borrowed_sack_packets);
	stats->input_borrowed_sack_bytes = SCTP_STATS_LOAD(input_borrowed_sack_bytes);
	stats->input_copied_packets = SCTP_STATS_LOAD(input_copied_packets);
	stats->input_copied_bytes = SCTP_STATS_LOAD(input_copied_bytes);
	stats->deferred_send_calls = SCTP_STATS_LOAD(deferred_send_calls);
	stats->flush_calls = SCTP_STATS_LOAD(flush_calls);
#endif
}

void
usrsctp_reset_sender_fast_path_stats(void)
{
#if defined(SCTP_FAST_PATH_STATS)
	SCTP_STATS_CLEAR(output_direct_packets);
	SCTP_STATS_CLEAR(output_direct_bytes);
	SCTP_STATS_CLEAR(output_scratch_packets);
	SCTP_STATS_CLEAR(output_scratch_bytes);
	SCTP_STATS_CLEAR(output_heap_packets);
	SCTP_STATS_CLEAR(output_heap_bytes);
	SCTP_STATS_CLEAR(input_borrowed_sack_packets);
	SCTP_STATS_CLEAR(input_borrowed_sack_bytes);
	SCTP_STATS_CLEAR(input_copied_packets);
	SCTP_STATS_CLEAR(input_copied_bytes);
	SCTP_STATS_CLEAR(deferred_send_calls);
	SCTP_STATS_CLEAR(flush_calls);
#endif
}
