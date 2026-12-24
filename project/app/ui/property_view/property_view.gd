@abstract 
class_name PropertyView extends HBoxContainer

@onready var label: Label = %Label

var target: Object = null
var property: StringName = &""

func bind_prop(i_target: Object, i_prop: StringName, i_display_name: String = "") -> void:
	if i_display_name.is_empty():
		i_display_name = i_prop
	
	label.text = i_display_name.capitalize()
	target = i_target
	property = i_prop
	
	refresh()


func unbind_prop() -> void:
	target = null
	property = &""


func is_bound() -> bool:
	return is_instance_valid(target) && !property.is_empty()


func write(value: Variant) -> void:
	if !is_bound():
		return
	target.set(property, value)


func read() -> Variant:
	if !is_bound():
		push_error("cannot read: no bound target property")
		return null
	return target.get(property)


@abstract func refresh() -> void
