/**************************************************************************/
/*  jolt_concave_polygon_shape_3d.cpp                                     */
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

#include "jolt_concave_polygon_shape_3d.h"

#include "../jolt_project_settings.h"
#include "../misc/jolt_type_conversions.h"

#include "core/os/os.h"
#include "core/templates/local_vector.h"

#include <Jolt/Physics/Collision/Shape/MeshShape.h>

namespace {

// Tasks whose shape no longer needs them, released once they finish so the pool can free them.
Mutex orphan_tasks_mutex;
LocalVector<WorkerThreadPool::TaskID> orphan_tasks;

} // namespace

JoltConcavePolygonShape3D::~JoltConcavePolygonShape3D() {
	_take_prebuild();
}

JPH::ShapeSettings::ShapeResult JoltConcavePolygonShape3D::_create_mesh_shape(const PackedVector3Array &p_faces) {
	const int vertex_count = (int)p_faces.size();
	const int face_count = vertex_count / 3;

	JPH::TriangleList jolt_faces;
	jolt_faces.reserve((size_t)face_count);

	const Vector3 *faces_begin = &p_faces[0];
	const Vector3 *faces_end = faces_begin + vertex_count;
	JPH::uint32 triangle_index = 0;

	for (const Vector3 *vertex = faces_begin; vertex != faces_end; vertex += 3) {
		const Vector3 *v0 = vertex + 0;
		const Vector3 *v1 = vertex + 1;
		const Vector3 *v2 = vertex + 2;

		// Jolt uses a different winding order, so we swizzle the vertices to account for that.
		jolt_faces.emplace_back(
				JPH::Float3((float)v2->x, (float)v2->y, (float)v2->z),
				JPH::Float3((float)v1->x, (float)v1->y, (float)v1->z),
				JPH::Float3((float)v0->x, (float)v0->y, (float)v0->z),
				0,
				triangle_index++);
	}

	JPH::MeshShapeSettings shape_settings(jolt_faces);
	shape_settings.mActiveEdgeCosThresholdAngle = JoltProjectSettings::active_edge_threshold_cos;
	shape_settings.mPerTriangleUserData = JoltProjectSettings::enable_ray_cast_face_index;

	return shape_settings.Create();
}

void JoltConcavePolygonShape3D::_run_prebuild(void *p_prebuild) {
	Prebuild *prebuild = static_cast<Prebuild *>(p_prebuild);

	uint8_t expected = Prebuild::QUEUED;
	if (prebuild->state.compare_exchange_strong(expected, Prebuild::RUNNING, std::memory_order_acq_rel)) {
		prebuild->result = _create_mesh_shape(prebuild->faces);
		prebuild->state.store(Prebuild::DONE, std::memory_order_release);
	}

	_unref_prebuild(prebuild);
}

void JoltConcavePolygonShape3D::_unref_prebuild(Prebuild *p_prebuild) {
	if (p_prebuild->refs.unref()) {
		memdelete(p_prebuild);
	}
}

void JoltConcavePolygonShape3D::_release_task(WorkerThreadPool::TaskID p_task) {
	WorkerThreadPool *pool = WorkerThreadPool::get_singleton();
	MutexLock lock(orphan_tasks_mutex);

	if (p_task != WorkerThreadPool::INVALID_TASK_ID) {
		orphan_tasks.push_back(p_task);
	}

	// Waiting on a finished task returns at once, without running other tasks meanwhile.
	for (uint32_t i = 0; i < orphan_tasks.size();) {
		if (pool->is_task_completed(orphan_tasks[i])) {
			pool->wait_for_task_completion(orphan_tasks[i]);
			orphan_tasks.remove_at_unordered(i);
		} else {
			i++;
		}
	}
}

JPH::ShapeSettings::ShapeResult JoltConcavePolygonShape3D::_take_prebuild() const {
	JPH::ShapeSettings::ShapeResult result;
	Prebuild *taken = nullptr;
	WorkerThreadPool::TaskID task = WorkerThreadPool::INVALID_TASK_ID;

	{
		MutexLock lock(prebuild_mutex);
		SWAP(taken, prebuild);
		SWAP(task, prebuild_task);
	}

	if (taken == nullptr) {
		return result;
	}

	uint8_t expected = Prebuild::QUEUED;
	if (!taken->state.compare_exchange_strong(expected, Prebuild::CLAIMED, std::memory_order_acq_rel)) {
		while (taken->state.load(std::memory_order_acquire) != Prebuild::DONE) {
			OS::get_singleton()->delay_usec(50);
		}

		result = taken->result;
	}

	_unref_prebuild(taken);
	_release_task(task);

	return result;
}

JPH::ShapeRefC JoltConcavePolygonShape3D::_build() const {
	const int vertex_count = (int)faces.size();
	const int excess_vertex_count = vertex_count % 3;

	if (unlikely(vertex_count == 0)) {
		return nullptr;
	}

	ERR_FAIL_COND_V_MSG(vertex_count < 3, nullptr, vformat("Failed to build Jolt Physics concave polygon shape with %s. It must have a vertex count of at least 3. This shape belongs to %s.", to_string(), _owners_to_string()));
	ERR_FAIL_COND_V_MSG(excess_vertex_count != 0, nullptr, vformat("Failed to build Jolt Physics concave polygon shape with %s. It must have a vertex count that is divisible by 3. This shape belongs to %s.", to_string(), _owners_to_string()));

	JPH::ShapeSettings::ShapeResult shape_result = _take_prebuild();

	if (!shape_result.IsValid() && !shape_result.HasError()) {
		shape_result = _create_mesh_shape(faces);
	}

	ERR_FAIL_COND_V_MSG(shape_result.HasError(), nullptr, vformat("Failed to build Jolt Physics concave polygon shape with %s. It returned the following error: '%s'. This shape belongs to %s.", to_string(), to_godot(shape_result.GetError()), _owners_to_string()));

	return JoltShape3D::with_double_sided(shape_result.Get(), back_face_collision);
}

AABB JoltConcavePolygonShape3D::_calculate_aabb() const {
	AABB result;

	for (int i = 0; i < faces.size(); ++i) {
		const Vector3 &vertex = faces[i];

		if (i == 0) {
			result.position = vertex;
		} else {
			result.expand_to(vertex);
		}
	}

	return result;
}

Variant JoltConcavePolygonShape3D::get_data() const {
	Dictionary data;
	data["faces"] = faces;
	data["backface_collision"] = back_face_collision;
	return data;
}

void JoltConcavePolygonShape3D::set_data(const Variant &p_data) {
	ERR_FAIL_COND(p_data.get_type() != Variant::DICTIONARY);

	const Dictionary data = p_data;

	const Variant maybe_faces = data.get("faces", Variant());
	ERR_FAIL_COND(maybe_faces.get_type() != Variant::PACKED_VECTOR3_ARRAY);

	const Variant maybe_back_face_collision = data.get("backface_collision", Variant());
	ERR_FAIL_COND(maybe_back_face_collision.get_type() != Variant::BOOL);

	_take_prebuild();

	faces = maybe_faces;
	back_face_collision = maybe_back_face_collision;

	aabb = _calculate_aabb();

	destroy();

	if (faces.size() >= 3 && faces.size() % 3 == 0 && faces.size() / 3 >= PREBUILD_MIN_FACES) {
		Prebuild *started = memnew(Prebuild);
		started->refs.init(2);
		started->faces = faces;

		MutexLock lock(prebuild_mutex);
		prebuild = started;
		prebuild_task = WorkerThreadPool::get_singleton()->add_native_task(&JoltConcavePolygonShape3D::_run_prebuild, started, false, SNAME("JoltConcavePolygonShape3D prebuild"));
	}
}

String JoltConcavePolygonShape3D::to_string() const {
	return vformat("{vertex_count=%d}", faces.size());
}
