class_name BrushView extends VBoxContainer

@export var controller: CalicoPaintController = null

@onready var modulate_color_view: ColorPropertyView = %ModulateColorView
@onready var radius_view: NumPropertyView = %RadiusView
@onready var opacity_view: NumPropertyView = %OpacityView
@onready var size_pressure_view: NumPropertyView = %SizePressureView
@onready var opacity_pressure_view: NumPropertyView = %OpacityPressureView


func _ready() -> void:
	if !controller:
		push_warning("missing paint controller")
		hide()
		return
	
	var brush: CalicoBrush = controller.get_brush()
	modulate_color_view.bind_color(brush, &"modulate_color", false)
	radius_view.bind_num(brush, &"radius", 0., 1024., 1., true)
	opacity_view.bind_num(brush, &"opacity", 0., 1., 1e-3)
	size_pressure_view.bind_num(brush, &"size_pressure_weight", 0., 1., 1e-3, false, "Size Pressure")
	opacity_pressure_view.bind_num(brush, &"opacity_pressure_weight", 0., 1., 1e-3, false, "Opacity pressure")
	
