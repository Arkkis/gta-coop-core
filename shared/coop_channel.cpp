#include "coop_channel.h"

void
EventChannel::Reset(bool queueToo)
{
	ackIn = 0;
	memset(window, 0, sizeof(window));
	if(queueToo) count = cursor = 0;
}

uint32
EventChannel::Queue(CoopEvent &e, uint32 now)
{
	uint32 dropped = 0;
	if(count == COOP_EVENT_QUEUE){	// the other side has not acknowledged anything for a while (a long stall): the oldest goes
		dropped = queue[0].seq;
		memmove(queue, queue + 1, (COOP_EVENT_QUEUE - 1)*sizeof(CoopEvent));
		memmove(sentAt, sentAt + 1, (COOP_EVENT_QUEUE - 1)*sizeof(uint32));
		memmove(sends, sends + 1, COOP_EVENT_QUEUE - 1);
		count--;
		if(cursor) cursor--;
	}
	e.seq = ++seq;
	e.atMs = now;
	sentAt[count] = 0;
	sends[count] = 0;
	queue[count++] = e;
	return dropped;
}

int
EventChannel::Fill(CoopEvent *out, uint32 now, int32 holdMs, int most, int32 gapMs)
{
	int ready = count;
	while(holdMs && ready > 0 && (int32)(now - queue[ready - 1].atMs) < holdMs) ready--;	// the queue is oldest first
	if(most > COOP_EVENTS_PER_PACKET) most = COOP_EVENTS_PER_PACKET;
	int n = ready < most ? ready : most;
	if(n < 0) n = 0;
	if(cursor >= ready) cursor = 0;
	// round the ready ones once at most: one sent within gapMs is skipped (a resend before its ack could come back only costs bytes)
	int got = 0;
	for(int looked = 0; looked < ready && got < n; looked++){
		int i = cursor;
		if(++cursor >= ready) cursor = 0;
		if(gapMs > 0 && sentAt[i] && (int32)(now - sentAt[i]) < gapMs) continue;
		out[got++] = queue[i];
	}
	// the room left: those that went out once only go again at once, so one lost packet does not hold them (and all behind) for a round trip
	for(int i = 0; gapMs > 0 && i < ready && got < n; i++)
		if(sends[i] == 1 && (int32)(now - sentAt[i]) < gapMs) out[got++] = queue[i];
	return got;
}

void
EventChannel::Sent(const CoopEvent *out, int n, uint32 now)
{
	for(int k = 0; k < n && count; k++){	// the queue holds consecutive seqs from queue[0]
		int32 i = (int32)(out[k].seq - queue[0].seq);
		if(i < 0 || i >= count) continue;
		sentAt[i] = now ? now : 1;
		if(sends[i] < 2) sends[i]++;
	}
}

void
EventChannel::Acked(uint32 ack)
{
	while(count && (int32)(queue[0].seq - ack) <= 0){
		memmove(queue, queue + 1, (count - 1)*sizeof(CoopEvent));
		memmove(sentAt, sentAt + 1, (count - 1)*sizeof(uint32));
		memmove(sends, sends + 1, count - 1);
		count--;
		if(cursor) cursor--;
	}
}

int
EventChannel::Receive(uint32 peerBase, const CoopEvent *ev, int n, bool discard, void (*apply)(const CoopEvent &, void *), void *ctx)
{
	int lost = 0;
	// it no longer holds what I wait for (dropped past its queue). (A peer that started its count over is caught by its session id)
	if((int32)(peerBase - ackIn) > 0){
		lost = (int32)(peerBase - ackIn);
		ackIn = peerBase;
	}
	for(int i = 0; i < n; i++){	// into the window: seen ones and anything further ahead than the window are dropped (it comes round again)
		int32 ahead = (int32)(ev[i].seq - ackIn);
		if(ahead >= 1 && ahead <= COOP_EVENT_QUEUE) window[ev[i].seq % COOP_EVENT_QUEUE] = ev[i];
	}
	// in order, as far as they go
	for(CoopEvent *e = &window[(ackIn + 1) % COOP_EVENT_QUEUE]; e->seq == ackIn + 1; e = &window[(ackIn + 1) % COOP_EVENT_QUEUE]){
		CoopEvent got = *e;
		e->seq = 0;
		ackIn = got.seq;
		if(!discard) apply(got, ctx);
	}
	return lost;
}

int32
WalletHostTake(WalletHost &w, uint32 epoch, int32 given)
{
	if(epoch != w.epoch){
		bool fresh = !w.newest || CoopNewer(epoch, w.newest);	// started at 0 since the host last looked: all of it is new
		if(fresh) w.newest = epoch;
		w.epoch = epoch;
		w.given = given;
		return fresh ? given : 0;
	}
	int32 d = given - w.given;
	w.given = given;
	return d;
}

int32
WalletApply(int32 balance, int32 d, int32 &owed)
{
	int64 b = (int64)balance + d;
	if(b < 0){
		owed += (int32)-b;
		b = 0;
	}
	int64 pay = owed < b ? owed : b;
	owed -= (int32)pay;
	return (int32)(b - pay);
}

// ---------------------------------------------------------------- the packet head, the handshake and the tagged blocks
bool
CoopProtocolAgree(uint16 mine, uint16 mineMin, uint16 theirs, uint16 theirsMin, uint16 *common)
{
	if(theirs < mineMin || mine < theirsMin) return false;
	*common = theirs < mine ? theirs : mine;
	return true;
}

bool
CoopReadHead(const uint8 *buf, int n, CoopWireHead *head)
{
	if(n < (int)sizeof(CoopWireHead)) return false;
	memcpy(head, buf, sizeof(CoopWireHead));
	return true;
}

bool
CoopReadHandshake(const uint8 *buf, int n, CoopHandshake *shake)
{
	if(n < (int)(sizeof(CoopWireHead) + sizeof(CoopHandshake))) return false;
	memcpy(shake, buf + sizeof(CoopWireHead), sizeof(CoopHandshake));
	return true;
}

bool
CoopBlockAdd(uint8 *buf, int cap, int *len, uint8 tag, const void *data, int bytes)
{
	if(bytes < 0 || bytes > COOP_BLOCK_MAX || *len < 0 || cap - *len < (int)sizeof(CoopBlockHead) + bytes) return false;
	CoopBlockHead h = { tag, (uint8)bytes };
	memcpy(buf + *len, &h, sizeof(h));
	if(bytes) memcpy(buf + *len + sizeof(h), data, bytes);
	*len += sizeof(h) + bytes;
	return true;
}

int
CoopBlocksEach(const uint8 *buf, int n, void (*fn)(uint8 tag, const uint8 *data, int len, void *ctx), void *ctx)
{
	if(n < 0) return -1;
	// walk them once to check every length against the end before any is used: a bad one drops them all
	int count = 0;
	for(int at = 0; at < n; count++){
		if(n - at < (int)sizeof(CoopBlockHead)) return -1;
		CoopBlockHead h;
		memcpy(&h, buf + at, sizeof(h));
		at += sizeof(h);
		if(h.len > n - at) return -1;
		at += h.len;
	}
	for(int at = 0; fn && at < n;){
		CoopBlockHead h;
		memcpy(&h, buf + at, sizeof(h));
		at += sizeof(h);
		fn(h.tag, buf + at, h.len, ctx);
		at += h.len;
	}
	return count;
}

void
CoopBlockCopy(void *dst, int size, const uint8 *data, int len)
{
	int take = len < size ? len : size;
	memcpy(dst, data, take);
	memset((uint8*)dst + take, 0, size - take);
}
