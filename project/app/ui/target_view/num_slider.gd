class_name NumSlider extends Range

const THEME_SCOPE: StringName = &"NumSlider"
const THEME_BACKGROUND: StringName = &"background"
const THEME_FILL: StringName = &"fill"
const THEME_FONT: StringName = &"font"
const THEME_FONT_SIZE: StringName = &"font_size"
const THEME_FONT_COLOR: StringName = &"font_color"

@export var show_fill: bool = true : set=_set_show_fill

var travel: float = 0. # total travelled distance (cumulative), monotonically increasing
var pressed: bool = false
var dragging: bool =  false
var line: LineEdit = null

func _set_show_fill(v: bool) -> void:
	show_fill = v
	queue_redraw()


func check_theme() -> void:
	for item: StringName in [THEME_BACKGROUND, THEME_FILL]:
		if !has_theme_stylebox(item, THEME_SCOPE):
			push_error("missing stylebox %s from theme type %s" % [item, THEME_SCOPE])
	
	

# Called when the node enters the scene tree for the first time.
func _ready() -> void:
	# check configuration
	check_theme()
	# resize cursor to hint at horizontal sliding
	mouse_default_cursor_shape = Control.CURSOR_HSIZE
	# bind signals from self
	value_changed.connect(_on_value_changed)
	changed.connect(queue_redraw)
	# create line editor
	line = LineEdit.new()
	line.hide()
	add_child(line)
	line.select_all_on_focus = true
	line.set_anchors_and_offsets_preset(PRESET_FULL_RECT)
	line.alignment = HORIZONTAL_ALIGNMENT_CENTER
	line.text_submitted.connect(func (_s: String) -> void: line_end_edit(true))
	line.focus_exited.connect(line_end_edit.bind(true))
	line.gui_input.connect(_on_line_gui_input)


func _on_value_changed(_v: float) -> void:
	queue_redraw()


func line_begin_edit() -> void:
	line.text = get_formatted_value()
	line.show()
	line.grab_focus()
	queue_redraw()


func line_end_edit(commit: bool) -> void:
	if !line.visible:
		return
	var s: String = line.text
	# hide line edit
	line.hide()
	if commit && s.is_valid_float():
		value = s.to_float()
	queue_redraw()


func is_currently_editing_line() -> bool:
	return line.visible

func _draw() -> void:
	var bg: StyleBox = get_theme_stylebox(THEME_BACKGROUND, THEME_SCOPE)
	draw_style_box(bg, Rect2(Vector2.ZERO, size))
	
	if show_fill:
		var fill: StyleBox = get_theme_stylebox(THEME_FILL, THEME_SCOPE)
		draw_style_box(fill, Rect2(Vector2.ZERO, Vector2(size.x * ratio, size.y)))
	
	# show text only when not editing the line
	if !is_currently_editing_line():
		var font: Font = get_theme_font(THEME_FONT, THEME_SCOPE)
		var font_color: Color = Color.WHITE 
		if has_theme_color(THEME_FONT_COLOR, THEME_SCOPE):
			font_color = get_theme_color(THEME_FONT_COLOR, THEME_SCOPE)
		var font_size: int = get_theme_font_size(THEME_FONT_SIZE, THEME_SCOPE)
		
		# height = ascent + descent
		var font_ascent: float = font.get_ascent(font_size) # how far above the baseline
		var font_descent: float = font.get_descent(font_size) # how far below the baseline
		var baseline: float = roundf((size.y + font_ascent - font_descent) * .5) # avoid half pixels
		draw_string(
			font, Vector2(0., baseline), get_formatted_value(), HORIZONTAL_ALIGNMENT_CENTER,  
			size.x, font_size, font_color
		)


func get_formatted_value() -> String:
	return String.num(value, step_decimals(step))


func _on_line_gui_input(event: InputEvent) -> void:
	if !is_currently_editing_line():
		return
	
	if event.is_action_pressed(&"ui_cancel"):
		line_end_edit(false)
		line.accept_event() # stop propagating this event


func _gui_input(event: InputEvent) -> void:
	if event is InputEventMouseButton:
		if event.button_index == MouseButton.MOUSE_BUTTON_LEFT:
			if event.pressed:
				travel = 0.
			else:
				if !dragging:
					line_begin_edit()
				dragging = false
			pressed = event.pressed
			accept_event()
	if pressed:
		if event is InputEventMouseMotion:
			travel += absf(event.relative.x)
			dragging = true
			var speed: float = 1.
			if event.shift_pressed:
				# slower changes when SHIFT is pressed
				speed = .1
			var delta_ratio = event.relative.x * speed
			value += delta_ratio * step
			accept_event()
