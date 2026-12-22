/**************************************************************************/
/*  parallel_batch.cpp                                                    */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             GODOT ENGINE                               */
/*                        https://godotengine.org                         */
/**************************************************************************/
/* Copyright (c) 2014-present Godot Engine contributors (see AUTHORS.md). */
/* Copyright (c) 2007-2014 Juan Linietsky, Ariel Manzur.                  */
/*                                                                        */
/* Permission is hereby granted, free of charge, to any person obtaining  */
/* a copy of this software and associated documentation files (the        */
/* "Software"), to deal in the Software without restriction, including    */
/* without limitation the rights to use, copy, modify, merge, publish,    */
/* distribute, sublicense, and/or sell copies of the Software, and to     */
/* permit persons to whom the Software is furnished to do so, subject to  */
/* the following conditions:                                              */
/*                                                                        */
/* The above copyright notice and this permission notice shall be         */
/* included in all copies or substantial portions of the Software.        */
/*                                                                        */
/* THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND,        */
/* EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF     */
/* MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. */
/* IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY   */
/* CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT,   */
/* TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE      */
/* SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.                 */
/**************************************************************************/

#include "parallel_batch.h"

#include "core/object/worker_thread_pool.h"
#include "core/os/mutex.h"
#include "core/templates/local_vector.h"
#include "core/templates/safe_refcount.h"

#include <thread>

struct ParallelBatchWork {
	ParallelBatch::Function function = nullptr;
	void *userdata = nullptr; // Only valid while an index is left to take.
	uint32_t count = 0;
	SafeNumeric<uint32_t> next;
	SafeNumeric<uint32_t> done;
	WorkerThreadPool::GroupID group = WorkerThreadPool::INVALID_TASK_ID;
};

static BinaryMutex parallel_batch_mutex;
static LocalVector<ParallelBatchWork *> parallel_batch_finished;

static void _parallel_batch_work(void *p_work, uint32_t p_worker) {
	ParallelBatchWork *work = static_cast<ParallelBatchWork *>(p_work);
	while (true) {
		const uint32_t index = work->next.postincrement();
		if (index >= work->count) {
			return;
		}
		work->function(work->userdata, index);
		work->done.increment();
	}
}

void ParallelBatch::run(uint32_t p_count, Function p_function, void *p_userdata) {
	WorkerThreadPool *pool = WorkerThreadPool::get_singleton();
	const int helpers = pool ? MIN((int)p_count / 2, pool->get_thread_count()) : 0;
	if (helpers == 0) {
		for (uint32_t i = 0; i < p_count; i++) {
			p_function(p_userdata, i);
		}
		return;
	}

	reap();

	ParallelBatchWork *work = memnew(ParallelBatchWork);
	work->function = p_function;
	work->userdata = p_userdata;
	work->count = p_count;
	work->group = pool->add_native_group_task(&_parallel_batch_work, work, helpers, helpers, true);

	_parallel_batch_work(work, 0);
	while (work->done.get() < p_count) {
		std::this_thread::yield();
	}

	{
		MutexLock lock(parallel_batch_mutex);
		parallel_batch_finished.push_back(work);
	}
	reap();
}

void ParallelBatch::reap() {
	WorkerThreadPool *pool = WorkerThreadPool::get_singleton();
	if (!pool) {
		return;
	}
	MutexLock lock(parallel_batch_mutex);
	for (uint32_t i = 0; i < parallel_batch_finished.size();) {
		ParallelBatchWork *work = parallel_batch_finished[i];
		if (pool->is_group_task_completed(work->group)) {
			pool->wait_for_group_task_completion(work->group);
			memdelete(work);
			parallel_batch_finished.remove_at_unordered(i);
		} else {
			i++;
		}
	}
}
