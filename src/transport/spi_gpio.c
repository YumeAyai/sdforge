/*
 * Software SPI over Linux GPIO.
 *
 * Two backends:
 *   - legacy sysfs (/sys/class/gpio), always available, slow;
 *   - GPIO character device v1 (/dev/gpiochipN), faster, offsets are
 *     line numbers within the chip, not global GPIO numbers.
 *
 * SPDX-License-Identifier: GPL-2.0-only
 */
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include <linux/gpio.h>

#include "sdforge/result.h"
#include "sdforge/util.h"
#include "spi_backend.h"

struct gpio_line {
	int pin; /* global number (sysfs) or offset (chardev) */
	int fd;
	bool output;
	bool owned; /* sysfs export performed by us */
};

struct gpio_priv {
	struct gpio_line clk;
	struct gpio_line mosi;
	struct gpio_line miso;
	struct gpio_line cs;
	bool chardev;
	unsigned delay_us;
};

static void spin_delay(unsigned us)
{
	uint64_t end;

	if (us == 0)
		return;
	end = sf_now_us() + us;
	while (sf_now_us() < end)
		;
}

static int sysfs_export(struct gpio_line *line, bool output)
{
	char path[PATH_MAX + 64];
	char dir[PATH_MAX + 16];
	char direction[8];
	int fd;
	int fd_dir;

	snprintf(dir, sizeof(dir), "/sys/class/gpio/gpio%d", line->pin);
	if (access(dir, F_OK) != 0) {
		int fd_export = open("/sys/class/gpio/export",
				     O_WRONLY | O_CLOEXEC);

		if (fd_export < 0)
			return SF_EPERM;
		{
			char num[16];
			int n = snprintf(num, sizeof(num), "%d", line->pin);

			if (write(fd_export, num, (size_t)n) != n) {
				close(fd_export);
				return SF_EIO;
			}
		}
		close(fd_export);
		line->owned = true;
		sf_sleep_ms(10);
	}
	snprintf(path, sizeof(path), "%s/direction", dir);
	fd_dir = open(path, O_WRONLY | O_CLOEXEC);
	if (fd_dir < 0)
		return SF_EPERM;
	sf_strlcpy(direction, output ? "out" : "in", sizeof(direction));
	if (write(fd_dir, direction, strlen(direction)) < 0) {
		close(fd_dir);
		return SF_EIO;
	}
	close(fd_dir);
	snprintf(path, sizeof(path), "%s/value", dir);
	fd = open(path, O_RDWR | O_CLOEXEC);
	if (fd < 0)
		fd = open(path, (output ? O_WRONLY : O_RDONLY) | O_CLOEXEC);
	if (fd < 0)
		return SF_EPERM;
	line->fd = fd;
	line->output = output;
	return SF_OK;
}

static int sysfs_set(struct gpio_line *line, bool value)
{
	char c = value ? '1' : '0';

	if (lseek(line->fd, 0, SEEK_SET) < 0)
		return SF_EIO;
	if (write(line->fd, &c, 1) != 1)
		return SF_EIO;
	return SF_OK;
}

static int sysfs_get(struct gpio_line *line, bool *value)
{
	char c = '0';

	if (lseek(line->fd, 0, SEEK_SET) < 0)
		return SF_EIO;
	if (read(line->fd, &c, 1) != 1)
		return SF_EIO;
	*value = (c == '1');
	return SF_OK;
}

static int chardev_request(int chip_fd, struct gpio_line *line, bool output,
			   const char *consumer)
{
	struct gpiohandle_request req;

	memset(&req, 0, sizeof(req));
	req.lineoffsets[0] = (unsigned int)line->pin;
	req.flags = output ? GPIOHANDLE_REQUEST_OUTPUT
			   : GPIOHANDLE_REQUEST_INPUT;
	req.default_values[0] = output ? 1 : 0;
	req.lines = 1;
	sf_strlcpy(req.consumer_label, consumer,
		   sizeof(req.consumer_label));
	if (ioctl(chip_fd, GPIO_GET_LINEHANDLE_IOCTL, &req) < 0)
		return SF_EIO;
	line->fd = req.fd;
	line->output = output;
	return SF_OK;
}

static int chardev_set(struct gpio_line *line, bool value)
{
	struct gpiohandle_data data;

	memset(&data, 0, sizeof(data));
	data.values[0] = value ? 1 : 0;
	if (ioctl(line->fd, GPIOHANDLE_SET_LINE_VALUES_IOCTL, &data) < 0)
		return SF_EIO;
	return SF_OK;
}

static int chardev_get(struct gpio_line *line, bool *value)
{
	struct gpiohandle_data data;

	memset(&data, 0, sizeof(data));
	if (ioctl(line->fd, GPIOHANDLE_GET_LINE_VALUES_IOCTL, &data) < 0)
		return SF_EIO;
	*value = data.values[0] != 0;
	return SF_OK;
}

static int line_set(struct gpio_priv *p, struct gpio_line *line, bool value)
{
	int rc = p->chardev ? chardev_set(line, value)
			    : sysfs_set(line, value);

	spin_delay(p->delay_us);
	return rc;
}

static int line_get(struct gpio_priv *p, struct gpio_line *line, bool *value)
{
	int rc = p->chardev ? chardev_get(line, value)
			    : sysfs_get(line, value);

	spin_delay(p->delay_us);
	return rc;
}

static int gpio_xfer(void *ctx, uint8_t *buf, size_t len)
{
	struct gpio_priv *p = ctx;
	size_t i;

	for (i = 0; i < len; i++) {
		uint8_t out = 0;
		int bit;

		for (bit = 7; bit >= 0; bit--) {
			bool in;

			if (line_set(p, &p->mosi, (buf[i] >> bit) & 1) != SF_OK)
				return SF_EIO;
			if (line_set(p, &p->clk, true) != SF_OK)
				return SF_EIO;
			if (line_get(p, &p->miso, &in) != SF_OK)
				return SF_EIO;
			out = (uint8_t)((out << 1) | (in ? 1 : 0));
			if (line_set(p, &p->clk, false) != SF_OK)
				return SF_EIO;
		}
		buf[i] = out;
	}
	return SF_OK;
}

static int gpio_cs(void *ctx, bool asserted)
{
	struct gpio_priv *p = ctx;

	/* Active-low chip select: assert drives the line low. */
	return line_set(p, &p->cs, !asserted);
}

static void gpio_backend_close(void *ctx)
{
	struct gpio_priv *p = ctx;
	struct gpio_line *lines[] = { &p->clk, &p->mosi, &p->miso, &p->cs };
	size_t i;

	if (!p)
		return;
	if (p->cs.fd >= 0)
		line_set(p, &p->cs, true);
	for (i = 0; i < SF_ARRAY_SIZE(lines); i++) {
		struct gpio_line *l = lines[i];

		if (l->fd >= 0) {
			close(l->fd);
			l->fd = -1;
		}
		if (!p->chardev && l->owned) {
			int fd = open("/sys/class/gpio/unexport",
				      O_WRONLY | O_CLOEXEC);

			if (fd >= 0) {
				char num[16];
				int n = snprintf(num, sizeof(num), "%d",
						 l->pin);

				if (n > 0)
					(void)write(fd, num, (size_t)n);
				close(fd);
			}
			l->owned = false;
		}
	}
	free(p);
}

int sf_spi_gpio_backend_init(const struct sf_transport_config *cfg,
			     struct sf_spi_backend *backend, char *err,
			     size_t errlen)
{
	struct gpio_priv *p;
	int chip_fd = -1;
	int rc;

	if (!cfg || !backend) {
		sf_set_error(err, errlen, "missing GPIO configuration");
		return SF_EINVAL;
	}
	if (cfg->spi.pin_clk < 0 || cfg->spi.pin_mosi < 0 ||
	    cfg->spi.pin_miso < 0 || cfg->spi.pin_cs < 0) {
		sf_set_error(err, errlen,
			     "all four GPIO pins must be configured");
		return SF_EINVAL;
	}
	if (cfg->spi.pin_clk == cfg->spi.pin_mosi ||
	    cfg->spi.pin_clk == cfg->spi.pin_miso ||
	    cfg->spi.pin_clk == cfg->spi.pin_cs ||
	    cfg->spi.pin_mosi == cfg->spi.pin_miso ||
	    cfg->spi.pin_mosi == cfg->spi.pin_cs ||
	    cfg->spi.pin_miso == cfg->spi.pin_cs) {
		sf_set_error(err, errlen, "GPIO pins must be distinct");
		return SF_EINVAL;
	}
	p = calloc(1, sizeof(*p));
	if (!p) {
		sf_set_error(err, errlen, "out of memory");
		return SF_ENOMEM;
	}
	p->chardev = cfg->spi.chardev;
	p->delay_us = cfg->spi.clk_delay_us;
	p->clk.pin = cfg->spi.pin_clk;
	p->mosi.pin = cfg->spi.pin_mosi;
	p->miso.pin = cfg->spi.pin_miso;
	p->cs.pin = cfg->spi.pin_cs;
	p->clk.fd = p->mosi.fd = p->miso.fd = p->cs.fd = -1;

	if (p->chardev) {
		char chip[PATH_MAX];

		if (cfg->spi.chip[0] == '/')
			sf_strlcpy(chip, cfg->spi.chip, sizeof(chip));
		else
			snprintf(chip, sizeof(chip), "/dev/%s",
				 cfg->spi.chip[0] ? cfg->spi.chip : "gpiochip0");
		chip_fd = open(chip, O_RDWR | O_CLOEXEC);
		if (chip_fd < 0) {
			sf_set_error(err, errlen, "cannot open %s: %s", chip,
				     strerror(errno));
			free(p);
			return SF_EPERM;
		}
		rc = chardev_request(chip_fd, &p->clk, true, "sdforge-clk");
		if (rc == SF_OK)
			rc = chardev_request(chip_fd, &p->mosi, true,
					     "sdforge-mosi");
		if (rc == SF_OK)
			rc = chardev_request(chip_fd, &p->miso, false,
					     "sdforge-miso");
		if (rc == SF_OK)
			rc = chardev_request(chip_fd, &p->cs, true,
					     "sdforge-cs");
		if (rc == SF_OK && (line_set(p, &p->clk, false) != SF_OK ||
				    line_set(p, &p->mosi, true) != SF_OK ||
				    line_set(p, &p->cs, true) != SF_OK))
			rc = SF_EIO;
		close(chip_fd);
		if (rc != SF_OK) {
			sf_set_error(err, errlen,
				     "GPIO line request failed (offsets are "
				     "relative to the selected chip)");
			/* Close any partially requested handles. */
			{
				struct gpio_line *lines[] = { &p->clk,
							      &p->mosi,
							      &p->miso,
							      &p->cs };
				size_t i;

				for (i = 0; i < SF_ARRAY_SIZE(lines); i++)
					if (lines[i]->fd >= 0)
						close(lines[i]->fd);
			}
			free(p);
			return rc;
		}
		snprintf(backend->detail, sizeof(backend->detail),
			 "chardev %s lines clk=%d mosi=%d miso=%d cs=%d",
			 cfg->spi.chip[0] ? cfg->spi.chip : "gpiochip0",
			 p->clk.pin, p->mosi.pin, p->miso.pin, p->cs.pin);
	} else {
		rc = sysfs_export(&p->clk, true);
		if (rc == SF_OK)
			rc = sysfs_export(&p->mosi, true);
		if (rc == SF_OK)
			rc = sysfs_export(&p->miso, false);
		if (rc == SF_OK)
			rc = sysfs_export(&p->cs, true);
		if (rc != SF_OK) {
			sf_set_error(err, errlen,
				     "cannot export GPIO %d/%d/%d/%d; check "
				     "root privileges and pin conflicts",
				     p->clk.pin, p->mosi.pin, p->miso.pin,
				     p->cs.pin);
			gpio_backend_close(p);
			return rc;
		}
		if (line_set(p, &p->clk, false) != SF_OK ||
		    line_set(p, &p->mosi, true) != SF_OK ||
		    line_set(p, &p->cs, true) != SF_OK) {
			sf_set_error(err, errlen, "cannot drive initial GPIO state");
			gpio_backend_close(p);
			return SF_EIO;
		}
		snprintf(backend->detail, sizeof(backend->detail),
			 "sysfs gpio clk=%d mosi=%d miso=%d cs=%d",
			 p->clk.pin, p->mosi.pin, p->miso.pin, p->cs.pin);
	}
	backend->io.ctx = p;
	backend->io.xfer = gpio_xfer;
	backend->io.cs = gpio_cs;
	backend->priv = p;
	backend->close = gpio_backend_close;
	backend->delay_us = p->delay_us;
	return SF_OK;
}

int sf_transport_open_spi_gpio(struct sf_transport **out,
			       const struct sf_transport_config *cfg, char *err,
			       size_t errlen)
{
	struct sf_spi_backend backend;
	int rc;

	memset(&backend, 0, sizeof(backend));
	rc = sf_spi_gpio_backend_init(cfg, &backend, err, errlen);
	if (rc != SF_OK)
		return rc;
	rc = sf_spi_transport_create(cfg, &backend, SF_TRANSPORT_SPI_GPIO, out,
				     err, errlen);
	if (rc != SF_OK && backend.close)
		backend.close(backend.priv);
	return rc;
}
