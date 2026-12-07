#include "Events.h"
#include <cstring>

std::unordered_map<Facility, std::unordered_set<EventQueue*>> Events::queues;
std::mutex Events::mut;

void Events::listen(Facility facility, EventQueue* queue){
	std::lock_guard lock(mut);

	queues[facility].insert(queue);
}

void Events::unlisten(EventQueue* queue){
	std::lock_guard lock(mut);

	for(auto& pair : queues){
		pair.second.erase(queue);
	}
}

void Events::post(Facility facility, const void* data, size_t size){
	// Hold the lock for the whole post. Posting is non-blocking (xQueueSend with
	// a 0 timeout), so this can't deadlock, and it guarantees unlisten() can't
	// return - and the listener's queue can't be deleted - while a post to that
	// queue is still in progress.
	std::lock_guard lock(mut);

	auto pair = queues.find(facility);
	if(pair == queues.end()) return;

	for(auto queue : pair->second){
		void* qData = nullptr;
		if(size != 0){
			qData = malloc(size);
			if(qData == nullptr) continue;
			memcpy(qData, data, size);
		}

		// Queue full: the event is dropped, so free its copy instead of leaking it
		if(!queue->post(facility, qData)){
			free(qData);
		}
	}
}


EventQueue::EventQueue(size_t count){
	queue = xQueueCreate(count, sizeof(InternalEvent));
}

EventQueue::~EventQueue(){
	reset();
	vQueueDelete(queue);
}

bool EventQueue::get(Event& event, TickType_t timeout){
	InternalEvent internal{};

	if(!xQueueReceive(queue, &internal, timeout)) return false;

	if(internal.killPill) return false;

	event = internal.evt;

	return true;
}

bool EventQueue::post(Facility facility, void* data){
	InternalEvent event = {
			.evt = {
					.facility = facility,
					.data = data
			},
			.killPill = false
	};

	return xQueueSend(queue, &event, 0) == pdTRUE;
}

void EventQueue::reset(){
	while(uxQueueMessagesWaiting(queue) > 0){
		Event evt = {};
		get(evt, 0);
		free(evt.data);
	}
}

void EventQueue::unblock(){
	InternalEvent event = {
			.killPill = true
	};

	xQueueSend(queue, &event, 0);
}
