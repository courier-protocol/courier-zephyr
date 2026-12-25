/*
 * Shell commands of the sample:
 *
 *   dovecave set <enrolment_id> <class_id>   two values of 32 hex digits from the provisioning
 *                                            file: enrolment_id and suit_class_id
 *   dovecave status
 *   dovecave hello                           sends hello again
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#include <errno.h>
#include <string.h>

#include <zephyr/shell/shell.h>
#include <zephyr/sys/util.h>

#include "app.h"

static bool parse_id(const char *text, uint8_t out[DC_ID_LEN])
{
	return strlen(text) == 2 * DC_ID_LEN &&
	       hex2bin(text, 2 * DC_ID_LEN, out, DC_ID_LEN) == DC_ID_LEN;
}

static int cmd_set(const struct shell *sh, size_t argc, char **argv)
{
	struct dc_ids ids;
	int r;

	ARG_UNUSED(argc);
	if (!parse_id(argv[1], ids.enrolment_id) || !parse_id(argv[2], ids.class_id)) {
		shell_error(sh, "dovecave set: an identifier has 32 hex digits");
		return -EINVAL;
	}
	r = app_ids_set(&ids);
	if (r != 0) {
		shell_error(sh, "dovecave set: %d", r);
		return r;
	}
	shell_print(sh, "identifiers stored");
	return 0;
}

static int cmd_status(const struct shell *sh, size_t argc, char **argv)
{
	struct app_status s;

	ARG_UNUSED(argc);
	ARG_UNUSED(argv);
	app_status_get(&s);
	shell_print(sh, "identifiers %s, accepted by Dovecave %s, last answer to hello %u.%02u",
		    s.has_ids ? "yes" : "no", s.accepted ? "yes" : "no", s.hello_code >> 5,
		    s.hello_code & 0x1f);
	shell_print(sh, "boot %u, configuration %llu, interval %u s, %u measurements wait", s.boot,
		    (unsigned long long)s.config_version, s.interval_s, (unsigned int)s.records);
	return 0;
}

static int cmd_hello(const struct shell *sh, size_t argc, char **argv)
{
	ARG_UNUSED(argc);
	ARG_UNUSED(argv);
	app_hello_request();
	shell_print(sh, "hello requested");
	return 0;
}

SHELL_STATIC_SUBCMD_SET_CREATE(dovecave_cmds,
	SHELL_CMD_ARG(set, NULL, "<enrolment_id> <class_id>, 32 hex digits each", cmd_set, 3, 0),
	SHELL_CMD_ARG(status, NULL, "state of the application", cmd_status, 1, 0),
	SHELL_CMD_ARG(hello, NULL, "send hello again", cmd_hello, 1, 0),
	SHELL_SUBCMD_SET_END);

SHELL_CMD_REGISTER(dovecave, &dovecave_cmds, "Dovecave device contract", NULL);
