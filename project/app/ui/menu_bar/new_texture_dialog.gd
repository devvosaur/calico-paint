class_name NewTextureDialog extends ConfirmationDialog

@onready var size_box: SpinBox = %SizeBox

func get_texture_size() -> Vector2i:
	var n: int = int(size_box.value)
	return Vector2i(n, n)
