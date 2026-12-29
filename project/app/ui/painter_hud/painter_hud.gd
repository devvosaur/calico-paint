class_name PainterHUD extends Control

const THEME_SCOPE: StringName = &"PainterHUD"
const THEME_BRUSH_OUTLINE_COLOR: StringName = &"brush_outline_color"
const THEME_STABILIZER_COLOR: StringName = &"stabilizer_color"


@export var controller: CalicoPaintController = null

var mouse_within_bounds: bool = false
var mouse_pos: Vector2 = Vector2.ZERO

func _ready() -> void:
	if !controller:
		push_warning("missing controller")
		return
	
	queue_redraw()


func _notification(what: int) -> void:
	match what:
		NOTIFICATION_MOUSE_ENTER:
			on_mouse_enter()
		NOTIFICATION_MOUSE_EXIT:
			on_mouse_exit()


func on_mouse_enter() -> void:
	mouse_within_bounds = true
	queue_redraw()


func on_mouse_exit() -> void:
	mouse_within_bounds = false
	queue_redraw()


func _process(_d: float) -> void:
	if mouse_within_bounds:
		queue_redraw()


func _gui_input(event: InputEvent) -> void:
	if event is InputEventMouse:
		mouse_pos = event.position

func _draw() -> void:
	if !controller:
		return
	
	if !mouse_within_bounds:
		return
	
	var brush: CalicoBrush = controller.get_brush()
	var r: float = brush.get_radius()
	var leash: float = controller.stroke_stabilizer_leash_length
	var brush_outline_color: Color = Color(.77, .77, .77, .77)
	if has_theme_color(THEME_BRUSH_OUTLINE_COLOR, THEME_SCOPE):
		brush_outline_color = get_theme_color(THEME_BRUSH_OUTLINE_COLOR, THEME_SCOPE)
	var stabilizer_color: Color = Color(.77, .77, .77, .77)
	if has_theme_color(THEME_STABILIZER_COLOR, THEME_SCOPE):
		stabilizer_color = get_theme_color(THEME_STABILIZER_COLOR, THEME_SCOPE)
	
	draw_circle(mouse_pos, r, brush_outline_color, false)
	draw_circle(mouse_pos, leash, stabilizer_color, false)
