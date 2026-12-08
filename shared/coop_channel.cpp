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
		count--;
		if(cursor) cursor--;
	}
	e.seq = ++seq;
	e.atMs = now;
	queue[count++] = e;
	return dropped;
}

int
EventChannel::Fill(CoopEvent *out, uint32 now, int32 holdMs)
{
	int ready = count;
	while(holdMs && ready > 0 && (int32)(now - queue[ready - 1].atMs) < holdMs) ready--;	// the queue is oldest first
	int n = ready < COOP_EVENTS_PER_PACKET ? ready : COOP_EVENTS_PER_PACKET;
	if(cursor >= ready) cursor = 0;
	for(int i = 0; i < n; i++){
		out[i] = queue[cursor];
		if(++cursor >= ready) cursor = 0;
	}
	return n;
}

void
EventChannel::Acked(uint32 ack)
{
	while(count && (int32)(queue[0].seq - ack) <= 0){
		memmove(queue, queue + 1, (count - 1)*sizeof(CoopEvent));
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
