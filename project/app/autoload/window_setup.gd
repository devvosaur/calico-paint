extends Node

func _ready() -> void:
	var screen: int = DisplayServer.window_get_current_screen()
	var usable_rect: Rect2i = DisplayServer.screen_get_usable_rect(screen)
	var new_size: Vector2i = Vector2i(usable_rect.size * .85)
	DisplayServer.window_set_size(new_size)
	var delta_pos: Vector2i = Vector2i(new_size.x >> 1, new_size.y >> 1)
	DisplayServer.window_set_position(usable_rect.get_center() - delta_pos)
