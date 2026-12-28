class_name PainterMenu extends MenuBar

enum FileItem { OPEN_MESH, NEW_TEXTURE, EXPORT }
const MESH_FILE_FILTERS: PackedStringArray = [ "*.glb, *.gltf ; glTF"]
const TEXTURE_FILE_FILTERS: PackedStringArray = [ "*.png ; PNG" ]

@export var controller: CalicoPaintController = null

@onready var file_menu: PopupMenu = %File
@onready var new_texture_dialog: NewTextureDialog = %NewTextureDialog

var mesh_dialog: FileDialog = null
var texture_dialog: FileDialog = null

func _cmd(k: Key) -> Key:
	return (KEY_MASK_CMD_OR_CTRL | k) as Key


func make_dialog(mode: FileDialog.FileMode, filters: PackedStringArray, on_selected: Callable) -> FileDialog:
	var dialog: FileDialog = FileDialog.new()
	dialog = FileDialog.new()
	dialog.file_mode = mode
	dialog.access = FileDialog.ACCESS_FILESYSTEM
	dialog.use_native_dialog = true
	dialog.filters = filters
	add_child(dialog)
	dialog.file_selected.connect(on_selected)
	return dialog


# Called when the node enters the scene tree for the first time.
func _ready() -> void:
	if !controller:
		push_warning("missing paint controller")
	
	file_menu.add_item("Open Mesh....", FileItem.OPEN_MESH, _cmd(KEY_O))
	file_menu.add_item("New Texture…", FileItem.NEW_TEXTURE, _cmd(KEY_N))
	file_menu.add_separator()
	file_menu.add_item("Export…", FileItem.EXPORT, _cmd(KEY_E))
	
	file_menu.id_pressed.connect(_on_file_item)
	
	# create mesh dialog
	mesh_dialog = make_dialog(FileDialog.FILE_MODE_OPEN_FILE, MESH_FILE_FILTERS, set_mesh)
	texture_dialog = make_dialog(FileDialog.FILE_MODE_SAVE_FILE,TEXTURE_FILE_FILTERS, export_texture)
	new_texture_dialog.confirmed.connect(_on_new_texture_confirmed)


func load_mesh(path: String) -> Mesh:
	var doc: GLTFDocument = GLTFDocument.new()
	var state: GLTFState = GLTFState.new()
	
	var err: Error = doc.append_from_file(path, state)
	if err != Error.OK:
		push_error("cannot load %s: (error) %s" % [path, error_string(err)])
		return null
		
	var scene: Node = doc.generate_scene(state)
	if !scene:
		push_error("cannot generate scene from %s" % path)
		return null
	
	if scene is MeshInstance3D:
		# fast path: the scene IS a mesh instance
		return scene.mesh
	
	var found: Array[Node] = scene.find_children("*", "MeshInstance3D", true, false)
	if found.is_empty():
		push_error("file %s does not contain a valid mesh" % path)
		return null
	
	return found[0].mesh


func set_mesh(path: String) -> void:
	if controller:
		var mesh: Mesh = load_mesh(path)
		if !mesh:
			return
		if mesh.get_surface_count() > 1:
			push_warning("only one surface is supported. Surface 0 will be used")
		if !CalicoPainter.is_mesh_compatible(mesh, 0):
			push_error("mesh at path %s is not supported" % path)
		controller.set_mesh(mesh)


func _on_new_texture_confirmed() -> void:
	set_texture(new_texture_dialog.get_texture_size())


func set_texture(i_size: Vector2i) -> void:
	if controller:
		controller.uv_texture_size = i_size


func _on_file_item(item: int) -> void:
	match item:
		FileItem.OPEN_MESH:
			open_mesh_dialog()
		FileItem.NEW_TEXTURE:
			open_new_texture_dialog()
		FileItem.EXPORT:
			open_texture_dialog()


func open_dialog(dialog: Window) -> void:
	dialog.popup_centered_ratio(0.6)


func open_texture_dialog() -> void:
	open_dialog(texture_dialog)


func export_texture(path: String) -> void:
	if controller:
		var texture: Texture2D = controller.get_target_texture()
		if texture:
			var err: Error = texture.get_image().save_png(path)
			if err != Error.OK:
				push_error("failed to save %s: (error) %s" % [path, error_string(err)])


func open_mesh_dialog() -> void:
	open_dialog(mesh_dialog)


func open_new_texture_dialog() -> void:
	new_texture_dialog.popup_centered()
