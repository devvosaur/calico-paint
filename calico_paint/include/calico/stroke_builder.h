#ifndef CALICO_STROKE_BUILDER_H
#define CALICO_STROKE_BUILDER_H
#include "calico/godot_types.h"
#include "calico/gpu_data.h"
namespace calico
{
class StrokeBuilder
{
public:

	void setup(uint32_t i_samples, float i_leash);
	bool has_pending_strokes() const { return !pending_strokes.is_empty(); }
	void clear();
	void add_sample(Vector2 pos, Vector2 tilt, float pressure);
	// emit the final segment if necessary (e.g. only one stored sample before finishing: create a degenerate segment)
	void finish_stroke();
	// drain pending strokes from this builder and push them into o_strokes
	void drain_strokes(LocalVector<gpu::StrokeSegment>& o_strokes);
	uint32_t get_sample_count() const { return sample_count; }
	float get_leash_length() const { return leash_length; }
	bool is_empty() const { return counter == 0; }
	// re-add the last sample, unchanged
	void repeat_last_sample();

private:
	struct Sample
	{
		double x;
		double y;
		double tilt_x;
		double tilt_y;
		double pressure;

		Sample operator+(const Sample& other) const
		{
			Sample res = *this;
			return (res += other);
		}
		Sample& operator+=(const Sample& other);
		Sample& operator/=(double d);
		Sample operator/(double d) const
		{
			Sample res = *this;
			return (res /= d);
		}
	};
	REQUIRE_PODLIKE(Sample)

	void add_sample(const Sample& s);

	uint32_t get_last_sample_idx() const { return (counter - 1) % sample_count; }
	static gpu::StrokePoint to_stroke_point(const Sample& s);
	static gpu::StrokeSegment make_segment(const Sample& a, const Sample& b);

	// LocalVector uses uint32_t indices by default
	uint32_t sample_count = 1; // number of samples used for the rolling mean. The first sample_count samples will be averaged on fewer samples
	uint32_t counter = 0;
	float leash_length = 0.f; // reject samples that are closer than this to the last sample. Set to 0 to disable
	float leash_sq = 0.f; 
	LocalVector<Sample> samples = {};
	Sample last_avg_sample = {};
	LocalVector<gpu::StrokeSegment> pending_strokes = {};
};
}
#endif // CALICO_STROKE_BUILDER_H