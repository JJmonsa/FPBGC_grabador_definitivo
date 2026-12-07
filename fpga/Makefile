# Construcción del diseño digital del grabador FPGBC

.DEFAULT_GOAL := all
.DELETE_ON_ERROR:

# Herramientas de síntesis, implementación y empaquetado.
YOSYS   ?= yosys
NEXTPNR ?= nextpnr-himbaechel
PACK    ?= gowin_pack

# Configuración del dispositivo.
DEVICE       := GW2AR-LV18EQ144PC8/I7
SYNTH_FAMILY := gw2a
FAMILY       := GW2A-18C
FREQ         := 40
TOP          := cart_top

# Directorios y archivos generados.
BUILD_DIR := build

SYNTH     := $(BUILD_DIR)/$(TOP)_synth.json
PNR       := $(BUILD_DIR)/$(TOP)_pnr.json
BITSTREAM := $(BUILD_DIR)/$(TOP).fs

# Restricciones físicas y temporales.
CST := constraints/cart.cst
SDC := constraints/cart.sdc

# Módulos Verilog que forman el grabador.
SOURCES := \
    rtl/cart_spi.v \
    rtl/cart_mapper.v \
    rtl/flash_sequence.v \
    rtl/cart_bus.v \
    rtl/cart_reader.v \
    rtl/cart_top.v

.PHONY: all clean

# Objetivo principal: generar el bitstream.
all: $(BITSTREAM)

# Crear el directorio de resultados.
$(BUILD_DIR):
	mkdir -p "$@"

# Etapa 1: síntesis lógica.
# Convierte Verilog en recursos digitales Gowin.
$(SYNTH): $(SOURCES) Makefile | $(BUILD_DIR)
	"$(YOSYS)" -Q -T -q \
	    -l $(BUILD_DIR)/$(TOP)_synth.log \
	    -p 'read_verilog $(SOURCES); \
	        synth_gowin -family $(SYNTH_FAMILY) \
	        -top $(TOP) -json $@; \
	        check -assert; stat'

# Etapa 2: placement y routing.
# Asigna recursos físicos y comprueba la temporización.
$(PNR): $(SYNTH) $(CST) $(SDC) Makefile | $(BUILD_DIR)
	"$(NEXTPNR)" \
	    --device $(DEVICE) \
	    --top $(TOP) \
	    --json $(SYNTH) \
	    --write $@ \
	    --sdc $(SDC) \
	    --freq $(FREQ) \
	    --vopt family=$(FAMILY) \
	    --vopt cst=$(CST) \
	    --seed 1 \
	    --log $(BUILD_DIR)/$(TOP)_pnr.log

# Etapa 3: generación del bitstream.
# Los pines SSPI se reutilizan como GPIO tras configurar.
$(BITSTREAM): $(PNR) Makefile | $(BUILD_DIR)
	"$(PACK)" \
	    -d $(FAMILY) \
	    --sspi_as_gpio \
	    -o $(BUILD_DIR)/$(TOP).tmp.fs \
	    $(PNR)
	mv $(BUILD_DIR)/$(TOP).tmp.fs "$@"

# Eliminar únicamente los resultados de compilación.
clean:
	rm -rf -- "$(BUILD_DIR)"
