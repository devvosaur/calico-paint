class_name NumPropertyView extends PropertyView

## whether to show the slider or the num box
@export var show_fill: bool = true

@onready var slider: NumSlider = %Slider



func _ready() -> void:
	slider.value_changed.connect(write)
	slider.show_fill = show_fill


func bind_num(i_target: Object, i_prop: StringName, i_from: float, i_to: float, i_step: float, i_allow_greater: bool = false, i_display_name: String = "") -> void:
	unbind_prop()
	
	if !i_target || i_prop.is_empty():
		push_error("null object or empty property")
		return
	var t: int = typeof(i_target.get(i_prop))
	if t != TYPE_FLOAT && t != TYPE_INT:
		push_error("property %s of %s (class %s) is not numeric!" % [i_prop, i_target.to_string(), i_target.get_class()])
		return

	
	slider.set_block_signals(true)
	slider.min_value = i_from
	slider.max_value = i_to
	slider.allow_greater = i_allow_greater
	slider.step = i_step
	slider.set_block_signals(false)
	
	bind_prop(i_target, i_prop, i_display_name)



func refresh() -> void:
	if is_bound():
		slider.set_value_no_signal(read())
	
