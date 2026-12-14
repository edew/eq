/*
simlink.c -- engine side of the simulator protocol (see simproto.h).

All buffers are static and bounded; a malformed or oversized message from
the simulator is a protocol error and ends the process.
*/

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "simlink.h"

int		sim_active;
sim_addr_t	sim_local_addr;

void (*Sim_ErrorHook) (int quit, const char *text);

static int	sim_fd = -1;

/*
The clock: each frame starts at sim_frame_base (the previous base plus the
frame's time step). Within a frame every call advances it by
SIM_CALL_STEP, so busy-wait loops (Host_ShutdownServer waits up to three
seconds for clients) finish after a bounded number of calls. If a frame's
calls ran past the next base, the next base starts after them: the clock
never goes backwards.
*/
#define SIM_CALL_STEP	1.0e-4
static double	sim_frame_base;
static double	sim_frame_offset;

static unsigned char	in_buf[SIM_MESSAGE_MAX];
static unsigned char	out_buf[SIM_MESSAGE_MAX];
static int		out_len;	/* bytes after the message header */
static char		log_buf[SIM_LOG_MAX];
static int		log_len;
static int		log_truncated;

static sim_event_t	events[SIM_EVENTS_MAX];
static int		num_events;
static char		text_buf[SIM_EVENTS_MAX][SIM_TEXT_MAX + 1];

/*
Inbound packets wait in a receive queue until the engine reads them, like a
socket buffer: an engine that skips a frame (QW's client caps its frame rate)
still gets them on its next one. The queue is bounded; when full, new packets
are dropped, as a full socket buffer would.
*/
#define SIM_QUEUE_MAX	(SIM_PACKETS_MAX * 2)

typedef struct {
	sim_addr_t	from;
	int		offset;		/* into queue_store[queue_current] */
	int		length;
} sim_packet_t;

static unsigned char	queue_store[2][SIM_MESSAGE_MAX];
static int		queue_current;
static int		queue_used;		/* bytes of the current store */
static sim_packet_t	queue[SIM_QUEUE_MAX];
static int		queue_head;		/* next to read */
static int		queue_count;		/* entries from queue_head */

static void Sim_QueueCompact (void)
{
	int other = !queue_current;
	int used = 0;
	int i;

	for (i = 0; i < queue_count; i++) {
		sim_packet_t *p = &queue[queue_head + i];
		memcpy (queue_store[other] + used, queue_store[queue_current] + p->offset,
				p->length);
		queue[i].from = p->from;
		queue[i].offset = used;
		queue[i].length = p->length;
		used += p->length;
	}
	queue_current = other;
	queue_used = used;
	queue_head = 0;
}

static void Sim_QueuePacket (const unsigned char *rec, int length)
{
	int data_len = length - (int)sizeof(sim_addr_t);

	if (queue_count == SIM_QUEUE_MAX || queue_used + data_len > SIM_MESSAGE_MAX)
		return;		// receive buffer full: dropped
	memcpy (&queue[queue_count].from, rec, sizeof(sim_addr_t));
	memcpy (queue_store[queue_current] + queue_used, rec + sizeof(sim_addr_t), data_len);
	queue[queue_count].offset = queue_used;
	queue[queue_count].length = data_len;
	queue_used += data_len;
	queue_count++;
}

static void Sim_Fatal (const char *what)
{
	fprintf (stderr, "simlink: %s\n", what);
	if (sim_fd >= 0)
		Sim_Exit (SIM_EXIT_PROTOCOL, 3, what);
	exit (3);
}

static int ParseAddr (const char *s, sim_addr_t *addr)
{
	unsigned int a, b, c, d, port;

	if (sscanf (s, "%u.%u.%u.%u:%u", &a, &b, &c, &d, &port) != 5)
		return 0;
	if (a > 255 || b > 255 || c > 255 || d > 255 || port > 65535)
		return 0;
	addr->ip[0] = a;
	addr->ip[1] = b;
	addr->ip[2] = c;
	addr->ip[3] = d;
	addr->port = port;
	addr->pad = 0;
	return 1;
}

void Sim_Init (int argc, char **argv)
{
	int i;

	for (i = 1; i + 1 < argc; i++) {
		if (!strcmp (argv[i], "-simfd")) {
			sim_fd = atoi (argv[i + 1]);
			sim_active = 1;
		} else if (!strcmp (argv[i], "-simaddr")) {
			if (!ParseAddr (argv[i + 1], &sim_local_addr)) {
				fprintf (stderr, "simlink: bad -simaddr %s\n", argv[i + 1]);
				exit (3);
			}
		}
	}
	if (sim_active && sim_fd < 0)
		Sim_Fatal ("bad -simfd");
}

double Sim_Time (void)
{
	sim_frame_offset += SIM_CALL_STEP;
	return sim_frame_base + sim_frame_offset;
}

static void WriteAll (const unsigned char *data, int length)
{
	int done = 0;
	int n;

	while (done < length) {
		n = write (sim_fd, data + done, length - done);
		if (n < 0 && errno == EINTR)
			continue;
		if (n <= 0) {
			// The simulator is gone; nothing useful is left to do.
			_exit (3);
		}
		done += n;
	}
}

static int ReadAll (unsigned char *data, int length)
{
	int done = 0;
	int n;

	while (done < length) {
		n = read (sim_fd, data + done, length - done);
		if (n < 0 && errno == EINTR)
			continue;
		if (n <= 0)
			return 0;
		done += n;
	}
	return 1;
}

static void AddRecord (int kind, const void *a, int alen, const void *b, int blen)
{
	sim_rec_header_t h;
	int need = sizeof(h) + alen + blen;

	if (out_len + need > SIM_MESSAGE_MAX - (int)sizeof(sim_msg_header_t))
		Sim_Fatal ("reply overflow");
	h.kind = kind;
	h.reserved = 0;
	h.length = alen + blen;
	memcpy (out_buf + sizeof(sim_msg_header_t) + out_len, &h, sizeof(h));
	out_len += sizeof(h);
	if (alen) {
		memcpy (out_buf + sizeof(sim_msg_header_t) + out_len, a, alen);
		out_len += alen;
	}
	if (blen) {
		memcpy (out_buf + sizeof(sim_msg_header_t) + out_len, b, blen);
		out_len += blen;
	}
}

static void FlushLog (void)
{
	static const char marker[] = "\n[simlink: log truncated]\n";

	if (log_truncated) {
		if (log_len + (int)sizeof(marker) > SIM_LOG_MAX)
			log_len = SIM_LOG_MAX - sizeof(marker);
		memcpy (log_buf + log_len, marker, sizeof(marker) - 1);
		log_len += sizeof(marker) - 1;
	}
	if (log_len)
		AddRecord (SIM_REC_LOG, log_buf, log_len, NULL, 0);
	log_len = 0;
	log_truncated = 0;
}

static void SendMessage (int type)
{
	sim_msg_header_t h;

	h.type = type;
	h.length = out_len;
	memcpy (out_buf, &h, sizeof(h));
	WriteAll (out_buf, sizeof(h) + out_len);
	out_len = 0;
}

double Sim_ReadFrame (void)
{
	sim_msg_header_t h;
	sim_rec_header_t r;
	sim_step_t step;
	int pos, have_step = 0;

	num_events = 0;
	Sim_QueueCompact ();

	if (!ReadAll ((unsigned char *)&h, sizeof(h)))
		Sim_Fatal ("simulator closed the link");
	if (h.length > SIM_MESSAGE_MAX)
		Sim_Fatal ("message too large");
	if (!ReadAll (in_buf, h.length))
		Sim_Fatal ("short message");
	if (h.type == SIM_MSG_QUIT)
		return -1;
	if (h.type != SIM_MSG_FRAME)
		Sim_Fatal ("unexpected message type");

	for (pos = 0; pos < (int)h.length; pos += r.length) {
		const unsigned char *p;

		if (pos + (int)sizeof(r) > (int)h.length)
			Sim_Fatal ("truncated record header");
		memcpy (&r, in_buf + pos, sizeof(r));
		pos += sizeof(r);
		if (r.length > h.length - pos)
			Sim_Fatal ("truncated record");
		p = in_buf + pos;

		switch (r.kind) {
		case SIM_REC_STEP:
			if (r.length != sizeof(step))
				Sim_Fatal ("bad step record");
			memcpy (&step, p, sizeof(step));
			have_step = 1;
			break;
		case SIM_REC_KEY:
		case SIM_REC_MOUSE:
			if (r.length != 8)
				Sim_Fatal ("bad input record");
			if (num_events == SIM_EVENTS_MAX)
				Sim_Fatal ("too many events");
			events[num_events].kind = r.kind == SIM_REC_KEY ?
				SIM_EVENT_KEY : SIM_EVENT_MOUSE;
			memcpy (&events[num_events].a, p, 4);
			memcpy (&events[num_events].b, p + 4, 4);
			events[num_events].text = NULL;
			num_events++;
			break;
		case SIM_REC_TEXT:
			if (r.length > SIM_TEXT_MAX)
				Sim_Fatal ("text event too long");
			if (num_events == SIM_EVENTS_MAX)
				Sim_Fatal ("too many events");
			memcpy (text_buf[num_events], p, r.length);
			text_buf[num_events][r.length] = 0;
			events[num_events].kind = SIM_EVENT_TEXT;
			events[num_events].a = events[num_events].b = 0;
			events[num_events].text = text_buf[num_events];
			num_events++;
			break;
		case SIM_REC_PACKET_IN:
			if (r.length < sizeof(sim_addr_t) ||
					r.length - sizeof(sim_addr_t) > SIM_PACKET_MAX)
				Sim_Fatal ("bad packet record");
			Sim_QueuePacket (p, r.length);
			break;
		default:
			Sim_Fatal ("unknown record kind");
		}
	}
	if (!have_step)
		Sim_Fatal ("frame without step");

	if (sim_frame_offset > step.dt_us / 1000000.0)
		sim_frame_base += sim_frame_offset;
	else
		sim_frame_base += step.dt_us / 1000000.0;
	sim_frame_offset = 0;
	return step.dt_us / 1000000.0;
}

int Sim_NumEvents (void)
{
	return num_events;
}

const sim_event_t *Sim_Event (int i)
{
	if (i < 0 || i >= num_events)
		Sim_Fatal ("event index out of range");
	return &events[i];
}

int Sim_NextPacket (sim_addr_t *from, unsigned char *buf, int max)
{
	sim_packet_t *p;

	for (;;) {
		if (queue_count == 0)
			return -1;
		p = &queue[queue_head++];
		queue_count--;
		if (p->length <= max)
			break;
		// too big for the engine: dropped, as by a real network
	}
	*from = p->from;
	memcpy (buf, queue_store[queue_current] + p->offset, p->length);
	return p->length;
}

void Sim_InjectPacket (const sim_addr_t *from, const void *data, int length)
{
	unsigned char rec[sizeof(sim_addr_t) + SIM_PACKET_MAX];

	if (length < 0 || length > SIM_PACKET_MAX)
		return;
	if (queue_head > 0)
		Sim_QueueCompact ();
	memcpy (rec, from, sizeof(*from));
	memcpy (rec + sizeof(*from), data, length);
	Sim_QueuePacket (rec, (int)sizeof(*from) + length);
}

void Sim_ClearPackets (void)
{
	queue_head = 0;
	queue_count = 0;
	queue_used = 0;
}

void Sim_SendPacket (const sim_addr_t *to, const void *data, int length)
{
	if (length < 0 || length > SIM_PACKET_MAX)
		Sim_Fatal ("outbound packet too large");
	AddRecord (SIM_REC_PACKET_OUT, to, sizeof(*to), data, length);
}

void Sim_Log (const char *text)
{
	int n = strlen (text);

	if (log_len + n > SIM_LOG_MAX - 64) {
		n = SIM_LOG_MAX - 64 - log_len;
		if (n < 0)
			n = 0;
		log_truncated = 1;
	}
	memcpy (log_buf + log_len, text, n);
	log_len += n;
}

void Sim_Probe (const sim_probe_t *probe)
{
	AddRecord (SIM_REC_PROBE, probe, sizeof(*probe), NULL, 0);
}

void Sim_FrameHash (unsigned int frame, unsigned long long hash)
{
	sim_framehash_t f;

	f.frame = frame;
	f.hash_lo = (uint32_t)hash;
	f.hash_hi = (uint32_t)(hash >> 32);
	AddRecord (SIM_REC_FRAMEHASH, &f, sizeof(f), NULL, 0);
}

void Sim_SendReply (void)
{
	FlushLog ();
	SendMessage (SIM_MSG_REPLY);
}

void Sim_Exit (int reason, int code, const char *text)
{
	static int exiting;
	sim_exit_t e;

	if (exiting)
		return;		// an error while reporting an error
	exiting = 1;

	// whatever the engine queued this frame goes first, as a reply
	FlushLog ();
	if (out_len)
		SendMessage (SIM_MSG_REPLY);

	e.reason = reason;
	e.code = code;
	AddRecord (SIM_REC_EXIT, &e, sizeof(e), text, strlen (text));
	SendMessage (SIM_MSG_EXIT);
}
