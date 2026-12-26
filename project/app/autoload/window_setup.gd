extends Node

const USABLE_SCREEN_RATIO: float = .85

func _ready() -> void:
	var window: Window = get_window()
	var screen: int = window.current_screen
	var usable_rect: Rect2i = DisplayServer.screen_get_usable_rect(screen)
	var cur_size: Vector2i = window.size
	# keep aspect
	# fit factors = RATIO * (w1/w0, h1/h0) with (w0, h0) current size and (w1, h1) usable size
	var fit_factors: Vector2 = Vector2(usable_rect.size) * USABLE_SCREEN_RATIO / Vector2(cur_size)
	# proportion: w0 : h0 = w1 : h1, thus w1 = w0 * (h1 / h0) and h1 = h0 * (w1 / w0)
	# furthermore, h0 * (h1/h0) = h1 and w0 * (w1/w0) = w1
	# so we can choose the minimum factor and it will preserve the aspect anyway
	var factor: float = minf(fit_factors.x, fit_factors.y)
	var new_size: Vector2i = Vector2i(Vector2(cur_size) * factor)
	window.size = new_size
	var delta_pos: Vector2i = Vector2i(new_size.x >> 1, new_size.y >> 1)
	window.position = usable_rect.get_center() - delta_pos
	# adapt to screen scale
	window.content_scale_factor = DisplayServer.screen_get_scale(screen)
