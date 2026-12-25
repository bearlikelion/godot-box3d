#include "box3d_globals.hpp"

#include "box3d_cpu_topology.hpp"

#include <box3d/constants.h>
#include <box3d/types.h>

#include <godot_cpp/classes/project_settings.hpp>
#include <godot_cpp/core/error_macros.hpp>
#include <godot_cpp/variant/dictionary.hpp>

#include <algorithm>

using namespace godot;

namespace {
const char *WORKER_COUNT_SETTING = "physics/box3d/worker_count";
const char *LENGTH_UNITS_SETTING = "physics/box3d/length_units_per_meter";

const char *SUB_STEPS_SETTING = "physics/box3d/simulation/sub_steps";
const char *ALLOW_SLEEP_SETTING = "physics/box3d/simulation/allow_sleep";
const char *CONTINUOUS_SETTING = "physics/box3d/simulation/continuous_collision";
const char *CONTACT_HERTZ_SETTING = "physics/box3d/simulation/contact_hertz";
const char *CONTACT_DAMPING_SETTING = "physics/box3d/simulation/contact_damping_ratio";
const char *CONTACT_SPEED_SETTING = "physics/box3d/simulation/contact_push_speed";
const char *BOUNCE_THRESHOLD_SETTING = "physics/box3d/simulation/bounce_velocity_threshold";
const char *MAX_LINEAR_SPEED_SETTING = "physics/box3d/limits/max_linear_velocity";

void define_setting(const char *p_name, const Variant &p_default, Variant::Type p_type, const char *p_hint, bool p_restart = false) {
	ProjectSettings *settings = ProjectSettings::get_singleton();
	if (!settings->has_setting(p_name)) {
		settings->set_setting(p_name, p_default);
	}
	settings->set_initial_value(p_name, p_default);
	settings->set_restart_if_changed(p_name, p_restart);
	Dictionary info;
	info["name"] = p_name;
	info["type"] = p_type;
	info["hint"] = p_type == Variant::BOOL ? PROPERTY_HINT_NONE : PROPERTY_HINT_RANGE;
	info["hint_string"] = p_hint;
	settings->add_property_info(info);
}

float get_float_setting(const char *p_name) {
	return (float)ProjectSettings::get_singleton()->get_setting_with_override(p_name);
}
} // namespace

void box3d_initialize() {
	define_setting(WORKER_COUNT_SETTING, 0, Variant::INT, "0,32,1", true);
	define_setting(LENGTH_UNITS_SETTING, 1.0, Variant::FLOAT, "0.01,100,0.01,or_greater", true);
	define_setting(SUB_STEPS_SETTING, 4, Variant::INT, "1,16,1,or_greater");
	define_setting(ALLOW_SLEEP_SETTING, true, Variant::BOOL, "");
	define_setting(CONTINUOUS_SETTING, true, Variant::BOOL, "");
	define_setting(CONTACT_HERTZ_SETTING, 30.0, Variant::FLOAT, "1,240,0.1,or_greater,suffix:Hz");
	define_setting(CONTACT_DAMPING_SETTING, 10.0, Variant::FLOAT, "0,20,0.1,or_greater");
	define_setting(CONTACT_SPEED_SETTING, 3.0, Variant::FLOAT, "0,20,0.01,or_greater,suffix:m/s");
	define_setting(BOUNCE_THRESHOLD_SETTING, 1.0, Variant::FLOAT, "0,10,0.01,or_greater,suffix:m/s");
	define_setting(MAX_LINEAR_SPEED_SETTING, 400.0, Variant::FLOAT, "1,1000,0.1,or_greater,suffix:m/s");
	const float length_units = get_float_setting(LENGTH_UNITS_SETTING);
	ERR_FAIL_COND_MSG(length_units <= 0.0f, "physics/box3d/length_units_per_meter must be greater than zero.");
	b3SetLengthUnitsPerMeter(length_units);
}

void box3d_deinitialize() {
	// No global Box3D shutdown is required.
}

void box3d_apply_world_settings(b3WorldDef &r_def) {
	const ProjectSettings *settings = ProjectSettings::get_singleton();
	const float length_units = b3GetLengthUnitsPerMeter();
	r_def.enableSleep = settings->get_setting_with_override(ALLOW_SLEEP_SETTING);
	r_def.enableContinuous = settings->get_setting_with_override(CONTINUOUS_SETTING);
	r_def.contactHertz = get_float_setting(CONTACT_HERTZ_SETTING);
	r_def.contactDampingRatio = get_float_setting(CONTACT_DAMPING_SETTING);
	r_def.contactSpeed = get_float_setting(CONTACT_SPEED_SETTING) * length_units;
	r_def.restitutionThreshold = get_float_setting(BOUNCE_THRESHOLD_SETTING) * length_units;
	r_def.maximumLinearSpeed = get_float_setting(MAX_LINEAR_SPEED_SETTING) * length_units;
}

int box3d_sub_step_count() {
	return MAX((int)ProjectSettings::get_singleton()->get_setting_with_override(SUB_STEPS_SETTING), 1);
}

int box3d_worker_count() {
	static const int count = []() {
		const int setting = (int)ProjectSettings::get_singleton()->get_setting_with_override(
				WORKER_COUNT_SETTING);
		return setting > 0 ? std::clamp(setting, 1, B3_MAX_WORKERS) : box3d_default_worker_count();
	}();
	return count;
}
