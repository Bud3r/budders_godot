/**************************************************************************/
/*  navigation_path_search_3d.cpp                                         */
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

#include "navigation_path_search_3d.h"

#include "core/object/worker_thread_pool.h"
#include "core/templates/list.h"
#include "core/templates/local_vector.h"
#include "servers/navigation_3d/navigation_server_3d.h"

// Fewer than the search slots of a map (navigation/pathfinding/max_threads), so a search
// on the main thread does not have to wait for one.
static constexpr int MAX_RUNNERS = 3;

static Mutex queue_mutex;
static List<Ref<NavigationPathSearch3D>> queue;
static LocalVector<WorkerThreadPool::TaskID> runners;
static int running = 0;

void NavigationPathSearch3D::submit(const Ref<NavigationPathSearch3D> &p_search) {
	WorkerThreadPool *pool = WorkerThreadPool::get_singleton();
	MutexLock lock(queue_mutex);

	queue.push_back(p_search);

	// Hand finished tasks back to the pool, this does not wait.
	for (int i = int(runners.size()) - 1; i >= 0; i--) {
		if (pool->is_task_completed(runners[i])) {
			pool->wait_for_task_completion(runners[i]);
			runners.remove_at_unordered(i);
		}
	}

	// A runner works through the whole queue, so many searches don't mean many tasks.
	if (running < CLAMP(pool->get_thread_count() / 3, 1, MAX_RUNNERS)) {
		running++;
		// High priority, as low priority tasks queue behind resource loads.
		runners.push_back(pool->add_native_task(&NavigationPathSearch3D::_run_queue, nullptr, true, SNAME("NavigationPathSearch3D")));
	}
}

void NavigationPathSearch3D::_run_queue(void *p_unused) {
	while (true) {
		Ref<NavigationPathSearch3D> search;
		{
			MutexLock lock(queue_mutex);
			if (queue.is_empty()) {
				running--;
				return;
			}
			search = queue.front()->get();
			queue.pop_front();
		}

		if (!search->cancelled.is_set()) {
			NavigationServer3D::get_singleton()->query_path(search->query, search->result);
		}
		search->done.set();
	}
}
