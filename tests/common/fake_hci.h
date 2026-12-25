/*
 * A Bluetooth controller inside the test: it records the advertising commands of the host and
 * simulates one connection to a central. It checks what the port sends to the controller. It is
 * no replacement for a radio test.
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef COURIER_TEST_FAKE_HCI_H_
#define COURIER_TEST_FAKE_HCI_H_

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

struct fake_adv {
	bool enabled;
	/* Values of the last commands. The address is in the order of the HCI: address[5] is the
	 * most significant byte.
	 */
	uint8_t type;
	uint8_t own_addr_type;
	uint16_t interval_min;
	uint16_t interval_max;
	uint8_t address[6];
	uint8_t data[31];
	uint8_t len;
	/* Counters since the start of the test. */
	uint32_t starts;
	uint32_t stops;
	uint32_t updates;
};

extern struct fake_adv fake_adv;

/* The next n commands that start advertising fail with this HCI status. */
void fake_hci_fail_starts(unsigned int n, uint8_t status);
/* A central connects. The advertising of the controller ends. */
void fake_hci_connect(void);
/* The central ends the connection. */
void fake_hci_disconnect(void);
bool fake_hci_connected(void);
/* Sends one ATT PDU of the central. */
void fake_hci_att_send(const uint8_t *pdu, size_t len);
/* Next ATT PDU of the device. Returns its length, or -EAGAIN after the timeout. */
int fake_hci_att_receive(uint8_t *pdu, size_t cap, int timeout_ms);

#endif
