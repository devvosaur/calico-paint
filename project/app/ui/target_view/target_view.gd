class_name TargetView extends VBoxContainer

@export var controller: CalicoPaintController = null

@onready var uv_texture: TextureRect = %UVTexture
@onready var wire_texture: TextureRect = %WireTexture
@onready var mesh_uv_viewport: SubViewport = %MeshUVViewport
@onready var mesh_instance: MeshInstance3D = %MeshInstance

func _ready() -> void:
	if controller:
		mesh_instance.mesh = controller.get_mesh()
		uv_texture.texture = controller.get_target_texture()
		controller.mesh_changed.connect(_on_controller_mesh_changed)
	else:
		push_warning("missing controller")
	
	print(uv_texture.size)
	mesh_uv_viewport.size = uv_texture.size
	
	wire_texture.resized.connect(_on_wire_texture_resized)
	wire_texture.texture = mesh_uv_viewport.get_texture()
	_redraw_wire()


func _on_controller_mesh_changed() -> void:
	mesh_instance.mesh = controller.get_mesh()
	_redraw_wire()


func _on_wire_texture_resized() -> void:
	mesh_uv_viewport.size = uv_texture.size
	_redraw_wire()


func _redraw_wire() -> void:
	mesh_uv_viewport.render_target_update_mode = SubViewport.UPDATE_ONCE
