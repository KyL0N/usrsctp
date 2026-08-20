/*-
 * SPDX-License-Identifier: BSD-3-Clause
 *
 * Copyright (c) 2026 KyL0N
 */

#ifndef _USER_FAST_PATH_H_
#define _USER_FAST_PATH_H_

#include <stddef.h>
#include <stdint.h>

#define USRSCTP_SENDER_FAST_PATH_STATS_VERSION 1
#define USRSCTP_SENDER_FAST_PATH_FEATURE_OUTPUT_SCRATCH 0x00000001U
#define USRSCTP_SENDER_FAST_PATH_FEATURE_BORROW_SACK    0x00000002U
#define USRSCTP_SENDER_FAST_PATH_FEATURE_STATS          0x00000004U
#ifndef USRSCTP_SENDER_FAST_PATH_STATS_DEFINED
#define USRSCTP_SENDER_FAST_PATH_STATS_DEFINED
struct usrsctp_sender_fast_path_stats {
	uint32_t version;
	uint32_t features;
	uint64_t output_direct_packets;
	uint64_t output_direct_bytes;
	uint64_t output_scratch_packets;
	uint64_t output_scratch_bytes;
	uint64_t output_heap_packets;
	uint64_t output_heap_bytes;
	uint64_t input_borrowed_sack_packets;
	uint64_t input_borrowed_sack_bytes;
	uint64_t input_copied_packets;
	uint64_t input_copied_bytes;
	uint64_t deferred_send_calls;
	uint64_t flush_calls;
};
#endif

struct mbuf;

typedef int (*sctp_conn_output_t)(void *, void *, size_t, uint8_t, uint8_t);

int sctp_userspace_conn_output_mbuf(struct mbuf *m, size_t length,
                                   sctp_conn_output_t output, void *addr,
                                   uint8_t tos, uint8_t set_df);

#define SCTP_FAST_PATH_OUTPUT_DIRECT  0
#define SCTP_FAST_PATH_OUTPUT_SCRATCH 1
#define SCTP_FAST_PATH_OUTPUT_HEAP    2
#define SCTP_SEND_DEFER_OUTPUT 0x40000000

#if defined(SCTP_FAST_PATH_STATS)
void sctp_fast_path_record_output(unsigned int path, size_t length);
void sctp_fast_path_record_input(int borrowed_sack, size_t length);
void sctp_fast_path_record_deferred_send(void);
void sctp_fast_path_record_flush(void);
#else
#define sctp_fast_path_record_output(path, length) do { (void)(path); (void)(length); } while (0)
#define sctp_fast_path_record_input(borrowed, length) do { (void)(borrowed); (void)(length); } while (0)
#define sctp_fast_path_record_deferred_send() do { } while (0)
#define sctp_fast_path_record_flush() do { } while (0)
#endif

void usrsctp_get_sender_fast_path_stats(struct usrsctp_sender_fast_path_stats *stats);
void usrsctp_reset_sender_fast_path_stats(void);

#endif
