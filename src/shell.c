/*
 * Courier: shell commands for the developer path of provisioning.
 *
 *   courier status
 *   courier provision <subject> [claim]   the device creates its key, prints the registration
 *   courier credential                    prints the registration line again
 *   courier bind <server-name> <cred_r in hex>
 *   courier send <binding> <path> <text>
 *
 * The registration line is "courier-registration:1:<CRED_I in hex>". It holds only
 * public data. scripts/provision.py does all steps over the serial port.
 * scripts/registration.py turns a console capture into the files that a server operator needs.
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#include <errno.h>
#include <stdlib.h>
#include <string.h>

#include <zephyr/kernel.h>
#include <zephyr/shell/shell.h>
#include <zephyr/sys/util.h>

#include <courier/courier.h>

static int print_registration(const struct shell *sh)
{
	static uint8_t cred[COURIER_CRED_MAX];
	static char hex[2 * COURIER_CRED_MAX + 1];
	int n = courier_credential_get(cred, sizeof(cred));

	if (n < 0) {
		shell_error(sh, "no identity (%d)", n);
		return n;
	}
	(void)bin2hex(cred, (size_t)n, hex, sizeof(hex));
	shell_print(sh, "courier-registration:1:%s", hex);
	return 0;
}

static int cmd_status(const struct shell *sh, size_t argc, char **argv)
{
	struct courier_status s;
	int r = courier_status_get(&s);

	ARG_UNUSED(argc);
	ARG_UNUSED(argv);
	if (r != 0) {
		shell_error(sh, "status: %d", r);
		return r;
	}
	shell_print(sh, "identity %s, server %s, key exchange %s",
		    s.has_identity ? "yes" : "no", s.bindings != 0 ? "yes" : "no",
		    s.active != 0 ? "complete" : "open");
	shell_print(sh, "bindings 0x%02x, active 0x%02x, radio state %u, connection budget %u",
		    s.bindings, s.active, s.state, s.connection_budget);
	return 0;
}

#ifdef CONFIG_COURIER_FW_UPDATE
static int cmd_fw(const struct shell *sh, size_t argc, char **argv)
{
	ARG_UNUSED(argc);
	ARG_UNUSED(argv);
	shell_print(sh, "firmware update state %d%s", courier_fw_state(),
		    courier_fw_trial_pending() ? ", self test pending" : "");
	return 0;
}
#else
#define cmd_fw NULL
#endif

static int cmd_provision(const struct shell *sh, size_t argc, char **argv)
{
	uint8_t code[16];
	char hex[33];
	bool claim = argc > 2 && strcmp(argv[2], "claim") == 0;
	int r = courier_identity_create(argv[1], claim ? code : NULL);

	if (r == -EALREADY) {
		shell_warn(sh, "the device has an identity; it is not replaced");
	} else if (r != 0) {
		shell_error(sh, "provision: %d", r);
		return r;
	} else if (claim) {
		/* The claim code is shown once. The device keeps only its hash. */
		(void)bin2hex(code, sizeof(code), hex, sizeof(hex));
		shell_print(sh, "courier-claim-code:1:%s", hex);
		memset(code, 0, sizeof(code));
		memset(hex, 0, sizeof(hex));
	}
	return print_registration(sh);
}

static int cmd_credential(const struct shell *sh, size_t argc, char **argv)
{
	ARG_UNUSED(argc);
	ARG_UNUSED(argv);
	return print_registration(sh);
}

static int cmd_bind(const struct shell *sh, size_t argc, char **argv)
{
	static uint8_t cred[COURIER_CRED_MAX];
	size_t n = hex2bin(argv[2], strlen(argv[2]), cred, sizeof(cred));
	int r;

	ARG_UNUSED(argc);
	if (n == 0) {
		shell_error(sh, "cred_r is no hex string of at most %d bytes", COURIER_CRED_MAX);
		return -EINVAL;
	}
	r = courier_bind(argv[1], cred, n);
	if (r < 0) {
		shell_error(sh, "bind: %d", r);
		return r;
	}
	shell_print(sh, "binding %d to %s", r, argv[1]);
	return 0;
}

static int cmd_send(const struct shell *sh, size_t argc, char **argv)
{
	uint32_t id = 0;
	int r;

	ARG_UNUSED(argc);
	r = courier_send((uint8_t)strtoul(argv[1], NULL, 10), COURIER_CODE_POST, argv[2],
			 COURIER_FORMAT_TEXT, (const uint8_t *)argv[3], strlen(argv[3]), 0, &id);
	if (r != 0) {
		shell_error(sh, "send: %d", r);
		return r;
	}
	shell_print(sh, "uplink %u queued", id);
	return 0;
}

SHELL_STATIC_SUBCMD_SET_CREATE(courier_cmds,
	SHELL_CMD_ARG(status, NULL, "state of the stack", cmd_status, 1, 0),
	SHELL_CMD_ARG(provision, NULL, "<subject> [claim]: create the identity", cmd_provision, 2, 1),
	SHELL_CMD_ARG(credential, NULL, "print the registration line", cmd_credential, 1, 0),
	SHELL_CMD_ARG(bind, NULL, "<server-name> <cred_r hex>", cmd_bind, 3, 0),
	SHELL_CMD_ARG(send, NULL, "<binding> <path> <text>", cmd_send, 4, 0),
	SHELL_COND_CMD_ARG(CONFIG_COURIER_FW_UPDATE, fw, NULL, "state of the firmware update",
			   cmd_fw, 1, 0),
	SHELL_SUBCMD_SET_END);

SHELL_CMD_REGISTER(courier, &courier_cmds, "Courier device stack", NULL);
