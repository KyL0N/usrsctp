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
#include <netinet/sctp_pcb.h>
#include <netinet/sctputil.h>

static int
expect_u64(const char *name, uint64_t actual, uint64_t expected)
{
	if (actual == expected) {
		return (0);
	}
	fprintf(stderr, "%s: expected %llu, got %llu\n", name,
	        (unsigned long long)expected, (unsigned long long)actual);
	return (1);
}

int
main(void)
{
	struct sctp_association asoc;
	struct sctp_tmit_chunk acked;
	struct sctp_tmit_chunk abandoned;
	struct sctp_stream_queue_pending pending;
	int failed = 0;

	memset(&asoc, 0, sizeof(asoc));
	memset(&acked, 0, sizeof(acked));
	memset(&abandoned, 0, sizeof(abandoned));
	memset(&pending, 0, sizeof(pending));

	sctp_media_sender_account_submitted(&asoc, 11, 16000, true);
	sctp_media_sender_account_submitted(&asoc, 11, 384, false);
	sctp_media_sender_account_submitted(&asoc, 0, 999, true);

	acked.rec.data.context = 11;
	acked.media_payload_size = 1200;
	sctp_media_sender_account_ack(&asoc, &acked);
	sctp_media_sender_account_ack(&asoc, &acked);
	sctp_media_sender_account_retransmit(&asoc, &acked);
	sctp_media_sender_account_retransmit(&asoc, &acked);

	asoc.media_cancel_active = 1;
	abandoned.rec.data.context = 12;
	abandoned.media_payload_size = 800;
	sctp_media_sender_account_abandon_chunk(&asoc, &abandoned);
	sctp_media_sender_account_abandon_chunk(&asoc, &abandoned);
	pending.context = 13;
	pending.length = 400;
	sctp_media_sender_account_abandon_pending(&asoc, &pending);
	asoc.media_cancel_active = 0;

	/* An ACK observed before an eventual PR skip remains delivered and must
	 * not be counted a second time as abandoned. */
	asoc.media_cancel_active = 1;
	sctp_media_sender_account_abandon_chunk(&asoc, &acked);
	asoc.media_cancel_active = 0;

	failed |= expect_u64("submitted bytes", asoc.media_submitted_payload_bytes,
	                     16384);
	failed |= expect_u64("submitted messages", asoc.media_submitted_messages, 1);
	failed |= expect_u64("acked bytes", asoc.media_acked_payload_bytes, 1200);
	failed |= expect_u64("retransmitted bytes",
	                     asoc.media_retransmitted_payload_bytes, 2400);
	failed |= expect_u64("abandoned bytes", asoc.media_abandoned_payload_bytes,
	                     1200);
	failed |= expect_u64("canceled bytes", asoc.media_canceled_payload_bytes,
	                     1200);
	if (failed != 0) {
		return (EXIT_FAILURE);
	}
	printf("Media sender accounting: submitted=16384 acked=1200 retransmitted=2400 canceled=1200\n");
	return (EXIT_SUCCESS);
}
