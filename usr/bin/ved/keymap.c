#include "ved.h"

static const struct ved_key_binding keymap[] = {
	{ 0x00, VED_CMD_MARK },
	{ 0x01, VED_CMD_MOVE_HOME },
	{ 0x02, VED_CMD_MOVE_LEFT },
	{ 0x03, VED_CMD_COPY },
	{ 0x05, VED_CMD_MOVE_END },
	{ 0x06, VED_CMD_FIND },
	{ 0x07, VED_CMD_GOTO },
	{ 0x0b, VED_CMD_KILL },
	{ 0x0c, VED_CMD_TOGGLE_LINE_NUMBERS },
	{ 0x0e, VED_CMD_MOVE_DOWN },
	{ 0x10, VED_CMD_MOVE_UP },
	{ 0x11, VED_CMD_QUIT },
	{ 0x12, VED_CMD_REPLACE },
	{ 0x13, VED_CMD_SAVE },
	{ 0x14, VED_CMD_MARK },
	{ 0x16, VED_CMD_PASTE },
	{ 0x18, VED_CMD_CUT },
	{ 0x19, VED_CMD_REDO },
	{ 0x1a, VED_CMD_UNDO },
};

const struct ved_key_binding *ved_keymap_lookup(unsigned char key)
{
	for (size_t i = 0; i < sizeof(keymap) / sizeof(keymap[0]); i++) {
		if (keymap[i].key == key)
			return &keymap[i];
	}
	return NULL;
}
