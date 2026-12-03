# Single source of truth for schematic + PCB  (v2: knobs off-board, antenna clear zone)
PICO_PINS = {1:'GP0',2:'GP1',3:'GND',4:'GP2',5:'GP3',6:'GP4',7:'GP5',8:'GND',9:'GP6',10:'GP7',11:'GP8',12:'GP9',13:'GND',
 14:'GP10',15:'GP11',16:'GP12',17:'GP13',18:'GND',19:'GP14',20:'GP15',21:'GP16',22:'GP17',23:'GND',24:'GP18',25:'GP19',
 26:'GP20',27:'GP21',28:'GND',29:'GP22',30:'RUN',31:'GP26_A0',32:'GP27_A1',33:'AGND',34:'GP28_A2',35:'ADC_VREF',
 36:'3V3_OUT',37:'3V3_EN',38:'GND',39:'VSYS',40:'VBUS'}
PCM_PINS = {1:'SCK',2:'BCK',3:'DIN',4:'LCK',5:'GND',6:'VIN'}
KNOB_PINS = {1:'DUTY',2:'DECAY',3:'VIB',4:'3V3',5:'GND'}
FP_R  = 'Resistor_THT:R_Axial_DIN0207_L6.3mm_D2.5mm_P2.54mm_Vertical'
# Pico GND pins 18 and 23 sit under the antenna clear zone: left unconnected (the Pico ties all GND pins together)
COMP = {
 'U1': ('synth:Pico2W', 'Pico 2 W', 'synth:RaspberryPi_Pico2W_Socket',
        {3:'GND', 8:'GND', 13:'GND', 28:'GND', 33:'GND', 38:'GND',
         25:'MIDI_RX', 26:'I2S_BCK', 27:'I2S_LCK', 29:'I2S_DIN',
         31:'KNOB_DUTY', 32:'KNOB_DECAY', 34:'KNOB_VIB', 36:'+3V3', 39:'VSYS'}, ('pico', 44.0, 12.0)),
 'J2': ('synth:GY-PCM5102', 'GY-PCM5102', 'synth:GY-PCM5102_Socket',
        {1:'GND', 2:'I2S_BCK', 3:'I2S_DIN', 4:'I2S_LCK', 5:'GND', 6:'VSYS'}, ('at', 38.9, 35.2, 0)),
 'U2': ('Isolator:H11L1', 'H11L1', 'Package_DIP:DIP-6_W7.62mm_Socket',
        {1:'MIDI_A', 2:'MIDI_SINK', 4:'MIDI_RX', 5:'GND', 6:'+3V3'}, ('at', 18.5, 31.0, 0)),
 'J1': ('Connector_Audio:AudioJack3_SwitchTR', 'MIDI IN (TRS-A)', 'synth:Jack_3.5mm_PJ-307_5pin',
        {'R':'MIDI_SRC', 'T':'MIDI_SINK'}, ('at', 8.0, 47.5, 0)),
 'R1': ('Device:R', '220', FP_R, {1:'MIDI_SRC', 2:'MIDI_A'}, ('pads', (18.5, 42.0), (18.5, 39.46))),
 'D1': ('Device:D', '1N4148', 'Diode_THT:D_DO-35_SOD27_P2.54mm_Vertical_AnodeUp', {1:'MIDI_A', 2:'MIDI_SINK'}, ('pads', (22.0, 42.0), (22.0, 44.54))),
 'R2': ('Device:R', '1k', FP_R, {1:'+3V3', 2:'MIDI_RX'}, ('pads', (29.5, 31.0), (29.5, 33.54))),
 'C1': ('Device:C', '100nF', 'Capacitor_THT:C_Disc_D3.0mm_W1.6mm_P2.50mm', {1:'+3V3', 2:'GND'}, ('pads', (32.5, 31.0), (32.5, 33.5))),
 'C2': ('Device:C', '10uF', 'Capacitor_THT:C_Disc_D5.0mm_W2.5mm_P2.50mm', {1:'VSYS', 2:'GND'}, ('pads', (35.6, 47.9), (35.6, 45.4))),
 'J3': ('Connector_Generic:Conn_01x05', 'KNOBS', 'Connector_PinHeader_2.54mm:PinHeader_1x05_P2.54mm_Vertical',
        {1:'KNOB_DUTY', 2:'KNOB_DECAY', 3:'KNOB_VIB', 4:'+3V3', 5:'GND'}, ('rot', 45.72, 27.5, 90)),
 'H1': (None, '', 'MountingHole:MountingHole_3.2mm_M3', {}, ('at', 4.0, 4.0, 0)),
 'H2': (None, '', 'MountingHole:MountingHole_3.2mm_M3', {}, ('at', 4.0, 30.0, 0)),
 'H3': (None, '', 'MountingHole:MountingHole_3.2mm_M3', {}, ('at', 64.5, 27.8, 0)),
}
BOARD_W, BOARD_H = 70.0, 50.0
POWER_NETS = {'+3V3', 'VSYS'}
KEEPOUT = (0.0, 0.0, 28.8, 26.0)   # antenna clear zone: no copper pour, tracks or vias
