#include "calico/stroke_builder.h"
#include <godot_cpp/core/math.hpp>

using namespace godot;
namespace calico
{
gpu::StrokePoint StrokeBuilder::to_stroke_point(const StrokeBuilder::Sample& s)
{
	return gpu::StrokePoint{
		.pos = gpu::vec2{ .x = static_cast<float>(s.x), .y = static_cast<float>(s.y) },
		.tilt = gpu::pack_snorm2x16(static_cast<float>(s.tilt_x), static_cast<float>(s.tilt_y)),
		.strength = static_cast<float>(s.pressure)
	};
}

gpu::StrokeSegment StrokeBuilder::make_segment(const StrokeBuilder::Sample& a, const StrokeBuilder::Sample& b)
{
	return gpu::StrokeSegment{ .a = to_stroke_point(a), .b = to_stroke_point(b) };
}
void StrokeBuilder::setup(uint32_t i_samples, float i_leash)
{
	clear();
	sample_count = Math::max(i_samples, 1U); // at least one sample
	leash_length = Math::max(i_leash, 0.f);
	leash_sq = leash_length * leash_length;
	samples.resize(sample_count);
}
void StrokeBuilder::clear()
{
	pending_strokes.clear();
	counter = 0;
}
void StrokeBuilder::add_sample(Vector2 pos, Vector2 tilt, float pressure)
{
	bool first = counter == 0;
	if (!first)
	{
		std::size_t idx = (counter - 1) % sample_count;
		// decide whether to reject the sample, using the last averaged sample
		const Sample& last = last_avg_sample;
		float dx = static_cast<float>(pos.x - last.x);
		float dy = static_cast<float>(pos.y - last.y);
		float dist_sq = dx * dx + dy * dy;
		if (dist_sq < leash_sq)
		{
			// reject sample
			return;
		}
	}
	
	{
		// add
		std::size_t idx = counter % sample_count; // this is the first available index
		Sample& cur = samples[idx];
		cur.x = pos.x;
		cur.y = pos.y;
		cur.tilt_x = tilt.x;
		cur.tilt_y = tilt.y;
		cur.pressure = pressure;
		// increment cursor
		++counter;
	}

	if (first)
	{
		// first point, no average and no segment. Use it as is
		last_avg_sample = samples[0];
		return;
	}

	// emit segment
	const std::size_t window = Math::min(counter, std::size_t{ sample_count });
	std::size_t last = counter - 1; // safe: counter > 1
	Sample result = samples[last % sample_count]; // start from last sample
	for (std::size_t i = 1; i < window; ++i)
	{
		const std::size_t idx = (last - i) % sample_count; // decrement within window. This is safe since last >= window thanks to how window is computed, so no underflow error
		result += samples[idx];
	}
	result /= window;
	result.pressure = Math::clamp(result.pressure, 0., 1.);
	pending_strokes.push_back(make_segment(last_avg_sample, result));
	last_avg_sample = result; // update the last sample. The next sample will use this to push the stroke
}

void StrokeBuilder::finish_stroke()
{
	if (counter == 1)
	{
		pending_strokes.push_back(make_segment(last_avg_sample, last_avg_sample));
	}
}

void StrokeBuilder::drain_strokes(LocalVector<gpu::StrokeSegment>& o_strokes)
{
	const std::size_t count = pending_strokes.size();
	o_strokes.resize(count);
	std::memcpy(o_strokes.ptr(), pending_strokes.ptr(), count * sizeof(gpu::StrokeSegment));
	pending_strokes.clear(); // clear pending strokes
}

StrokeBuilder::Sample& StrokeBuilder::Sample::operator+=(const Sample& other)
{
	x += other.x;
	y += other.y;
	tilt_x += other.tilt_x;
	tilt_y += other.tilt_y;
	pressure += other.pressure;
	return *this;
}

StrokeBuilder::Sample& StrokeBuilder::Sample::operator/=(double d)
{
	x /= d;
	y /= d;
	tilt_x /= d;
	tilt_y /= d;
	pressure /= d;
	return *this;
}

}
