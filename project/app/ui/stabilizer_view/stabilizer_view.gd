class_name StabilizerView extends VBoxContainer

@export var controller: CalicoPaintController = null

@onready var sample_count_view: NumPropertyView = %SampleCountView
@onready var leash_length_view: NumPropertyView = %LeashLengthView

func _ready() -> void:
	if !controller:
		push_warning("missing paint controller")
		hide()
		return
	
	sample_count_view.bind_num(controller, &"stroke_stabilizer_sample_count", 1, 256, 1, true, "Sample Count")
	leash_length_view.bind_num(controller, &"stroke_stabilizer_leash_length", 0, 256., 1., true, "Leash Length")
