extends Node

func _ready() -> void:
	var screen: int = DisplayServer.window_get_current_screen()
	var usable_rect: Rect2i = DisplayServer.screen_get_usable_rect(screen)
	var cur_size: Vector2i = DisplayServer.window_get_size()
	# keep aspect
	# new height
	var h: int = int(usable_rect.size.y * .85)
	# height ratio (new / cur )
	var h_ratio: float = float(h) / max(cur_size.y, 1)
	# w0 : h0 = w1 : h1 <-> w1 = w0 * h1 / h0 = cur width * h_ratio
	var new_size: Vector2i = Vector2i(int(h_ratio * cur_size.x), h)
	DisplayServer.window_set_size(new_size)
	var delta_pos: Vector2i = Vector2i(new_size.x >> 1, new_size.y >> 1)
	DisplayServer.window_set_position(usable_rect.get_center() - delta_pos)
