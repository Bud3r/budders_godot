/**************************************************************************/
/*  jolt_concave_polygon_shape_3d.h                                       */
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

#pragma once

#include "jolt_shape_3d.h"

#include "core/object/worker_thread_pool.h"

#include <atomic>

class JoltConcavePolygonShape3D final : public JoltShape3D {
	AABB aabb;
	PackedVector3Array faces;
	bool back_face_collision = false;

	// Building the mesh's bounding volume tree is ~1 ms per thousand triangles. A big mesh starts
	// building in `set_data`, which for a scene's collision usually runs on a resource loader
	// thread, so the first body to use it finds the work done.
	//
	// Nothing ever blocks on a task that hasn't started: whoever needs the shape first claims a
	// queued build and does it inline, and the task then does nothing. Only a build already
	// running is waited for, by spinning, since it depends on nothing else. The task owns its own
	// copy of the faces, so the shape can change or go away without waiting for it.
	static constexpr int PREBUILD_MIN_FACES = 1024;

	struct Prebuild {
		enum State : uint8_t {
			QUEUED,
			RUNNING,
			DONE,
			CLAIMED,
		};

		std::atomic<uint8_t> state = QUEUED;
		SafeRefCount refs;
		PackedVector3Array faces;
		JPH::ShapeSettings::ShapeResult result;
	};

	mutable Mutex prebuild_mutex;
	mutable Prebuild *prebuild = nullptr;
	mutable WorkerThreadPool::TaskID prebuild_task = WorkerThreadPool::INVALID_TASK_ID;

	static void _run_prebuild(void *p_prebuild);
	static void _unref_prebuild(Prebuild *p_prebuild);
	static void _release_task(WorkerThreadPool::TaskID p_task);

	JPH::ShapeSettings::ShapeResult _take_prebuild() const;

	static JPH::ShapeSettings::ShapeResult _create_mesh_shape(const PackedVector3Array &p_faces);

	virtual JPH::ShapeRefC _build() const override;

	AABB _calculate_aabb() const;

public:
	virtual ~JoltConcavePolygonShape3D() override;

	virtual ShapeType get_type() const override { return ShapeType::SHAPE_CONCAVE_POLYGON; }
	virtual bool is_convex() const override { return false; }
	virtual bool has_back_face_collision() const override { return back_face_collision; }

	virtual Variant get_data() const override;
	virtual void set_data(const Variant &p_data) override;

	virtual float get_margin() const override { return 0.0f; }
	virtual void set_margin(float p_margin) override {}

	virtual AABB get_aabb() const override { return aabb; }

	String to_string() const;
};
