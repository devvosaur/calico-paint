class_name ColorPropertyView extends PropertyView

@onready var color_picker_btn: ColorPickerButton = %ColorPickerBtn

func _ready() -> void:
	color_picker_btn.color_changed.connect(write)


func bind_color(i_target: Object, i_prop: StringName, use_alpha: bool = false, i_display_name: String = "") -> void:
	unbind_prop()
	
	if !i_target || i_prop.is_empty():
		push_error("null object or empty property")
		return
	var t: int = typeof(i_target.get(i_prop))
	if t != TYPE_COLOR:
		push_error("property %s of %s (class %s) is not numeric!" % [i_prop, i_target.to_string(), i_target.get_class()])
		return
	
	color_picker_btn.edit_alpha = use_alpha
	
	bind_prop(i_target, i_prop, i_display_name)


func refresh() -> void:
	if is_bound():
		color_picker_btn.color = read()
