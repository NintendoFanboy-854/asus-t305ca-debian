// SPDX-License-Identifier: GPL-2.0
/*
 * OmniVision OV13850 CMOS Image Sensor driver for ASUS T305CA (IPU3)
 */

#include <linux/unaligned.h>
#include <linux/acpi.h>
#include <linux/clk.h>
#include <linux/delay.h>
#include <linux/gpio/consumer.h>
#include <linux/i2c.h>
#include <linux/mod_devicetable.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/pm_runtime.h>
#include <linux/regulator/consumer.h>
#include <media/v4l2-ctrls.h>
#include <media/v4l2-device.h>
#include <media/v4l2-event.h>
#include <media/v4l2-fwnode.h>

#include "ov13850_regs.h"

#define OV13850_XVCLK_FREQ		19200000

#define OV13850_REG_MODE_SELECT		0x0100
#define OV13850_MODE_STANDBY		0x00
#define OV13850_MODE_STREAMING		0x01

#define OV13850_REG_SOFTWARE_RST	0x0103

#define OV13850_REG_CHIP_ID		0x300a
#define OV13850_CHIP_ID			0xd850
#define OV13850_REG_REVISION		0x302a
#define OV13850_REV_R1A			0xb1

#define OV13850_REG_EXPOSURE		0x3500
#define OV13850_EXPOSURE_MIN		4
#define OV13850_EXPOSURE_STEP		1

#define OV13850_REG_ANALOGUE_GAIN	0x350a
#define OV13850_ANA_GAIN_MIN		0x80
#define OV13850_ANA_GAIN_MAX		0x7c0
#define OV13850_ANA_GAIN_STEP		1
#define OV13850_ANA_GAIN_DEFAULT	0x80

#define OV13850_REG_DGTL_GAIN_R		0x5056
#define OV13850_REG_DGTL_GAIN_G		0x5058
#define OV13850_REG_DGTL_GAIN_B		0x505a
#define OV13850_DGTL_GAIN_MIN		0
#define OV13850_DGTL_GAIN_MAX		0xfff
#define OV13850_DGTL_GAIN_STEP		1
#define OV13850_DGTL_GAIN_DEFAULT	0x400

#define OV13850_REG_VTS			0x380e
#define OV13850_VTS_MAX			0x7fff

#define OV13850_REG_GROUP_HOLD		0x3208
#define OV13850_REG_TEST_PATTERN	0x5e00

#define OV13850_NATIVE_WIDTH		4256
#define OV13850_NATIVE_HEIGHT		3168

#define OV13850_NUM_OF_SKIP_FRAMES	2

static const char * const ov13850_supply_names[] = {
	"avdd",
	"dvdd",
	"dovdd",
};

#define OV13850_NUM_SUPPLIES ARRAY_SIZE(ov13850_supply_names)

static const char * const ov13850_test_pattern_menu[] = {
	"Disabled",
	"Color Bar",
	"Color Bar Rolling",
	"Transparent Color Bar",
};

static const u8 ov13850_test_pattern_val[] = {
	0x00,
	0x80,
	0x84,
	0x88,
};

static const s64 link_freq_menu_items[] = {
	595200000,
	182400000,
};

struct ov13850_mode {
	u32 width;
	u32 height;
	u32 hts_r2a;
	u32 hts_r1a;
	u32 vts_def;
	u32 vts_min;
	u32 link_freq_index;
	struct v4l2_rect analog_crop;
	const struct ov13850_reg *r2a_regs;
	u32 nr_r2a_regs;
	const struct ov13850_reg *r1a_regs;
	u32 nr_r1a_regs;
};

static const struct ov13850_mode supported_modes[] = {
	{
		.width = 4224,
		.height = 3136,
		.hts_r2a = 4512,
		.hts_r1a = 4762,
		.vts_def = 3328,
		.vts_min = 3328,
		.link_freq_index = 0,
		.analog_crop = { 12, 4, 4224, 3136 },
		.r2a_regs = ov13850_r2a_4224x3136,
		.nr_r2a_regs = ARRAY_SIZE(ov13850_r2a_4224x3136),
		.r1a_regs = ov13850_r1a_4224x3136,
		.nr_r1a_regs = ARRAY_SIZE(ov13850_r1a_4224x3136),
	},
	{
		.width = 4208,
		.height = 3120,
		.hts_r2a = 4512,
		.hts_r1a = 4800,
		.vts_def = 3328,
		.vts_min = 3328,
		.link_freq_index = 0,
		.analog_crop = { 20, 12, 4208, 3120 },
		.r2a_regs = ov13850_r2a_4208x3120,
		.nr_r2a_regs = ARRAY_SIZE(ov13850_r2a_4208x3120),
		.r1a_regs = ov13850_r1a_4208x3120,
		.nr_r1a_regs = ARRAY_SIZE(ov13850_r1a_4208x3120),
	},
	{
		.width = 2112,
		.height = 1568,
		.hts_r2a = 2918,
		.hts_r1a = 2918,
		.vts_def = 1664,
		.vts_min = 1664,
		.link_freq_index = 1,
		.analog_crop = { 12, 4, 4224, 3136 },
		.r2a_regs = ov13850_r2a_2112x1568,
		.nr_r2a_regs = ARRAY_SIZE(ov13850_r2a_2112x1568),
		.r1a_regs = ov13850_r1a_2112x1568,
		.nr_r1a_regs = ARRAY_SIZE(ov13850_r1a_2112x1568),
	},
	{
		.width = 2112,
		.height = 1188,
		.hts_r2a = 2918,
		.hts_r1a = 2918,
		.vts_def = 1664,
		.vts_min = 1664,
		.link_freq_index = 1,
		.analog_crop = { 12, 384, 4224, 2376 },
		.r2a_regs = ov13850_r2a_2112x1188,
		.nr_r2a_regs = ARRAY_SIZE(ov13850_r2a_2112x1188),
		.r1a_regs = ov13850_r1a_2112x1188,
		.nr_r1a_regs = ARRAY_SIZE(ov13850_r1a_2112x1188),
	},
};

struct ov13850 {
	struct v4l2_subdev sd;
	struct media_pad pad;
	struct v4l2_fwnode_endpoint endpoint;

	struct v4l2_ctrl_handler ctrl_handler;
	struct v4l2_ctrl *link_freq;
	struct v4l2_ctrl *pixel_rate;
	struct v4l2_ctrl *vblank;
	struct v4l2_ctrl *hblank;
	struct v4l2_ctrl *exposure;
	struct v4l2_ctrl *analogue_gain;
	struct v4l2_ctrl *digital_gain;
	struct v4l2_ctrl *frame_sync_cluster[3];

	const struct ov13850_mode *cur_mode;

	struct clk *xvclk;
	struct regulator_bulk_data supplies[OV13850_NUM_SUPPLIES];
	struct gpio_desc *pwdn_gpio;
	struct gpio_desc *reset_gpio;

	struct mutex mutex;
	bool identified;
	bool is_r1a;
	bool streaming;
};

#define to_ov13850(_sd) container_of(_sd, struct ov13850, sd)

static u32 ov13850_mode_hts(const struct ov13850 *ov13850,
			    const struct ov13850_mode *mode)
{
	return ov13850->is_r1a ? mode->hts_r1a : mode->hts_r2a;
}

static int ov13850_read_reg(struct ov13850 *ov13850, u16 reg,
			    unsigned int len, u32 *val)
{
	struct i2c_client *client = v4l2_get_subdevdata(&ov13850->sd);
	struct i2c_msg msgs[2];
	__be32 data_be = 0;
	__be16 reg_addr_be = cpu_to_be16(reg);
	u8 *data_be_p = (u8 *)&data_be;
	int ret;

	if (len > 4)
		return -EINVAL;

	msgs[0].addr = client->addr;
	msgs[0].flags = 0;
	msgs[0].len = 2;
	msgs[0].buf = (u8 *)&reg_addr_be;

	msgs[1].addr = client->addr;
	msgs[1].flags = I2C_M_RD;
	msgs[1].len = len;
	msgs[1].buf = &data_be_p[4 - len];

	ret = i2c_transfer(client->adapter, msgs, ARRAY_SIZE(msgs));
	if (ret != ARRAY_SIZE(msgs))
		return ret < 0 ? ret : -EIO;

	*val = be32_to_cpu(data_be);
	return 0;
}

static int ov13850_write_reg(struct ov13850 *ov13850, u16 reg,
			     unsigned int len, u32 val)
{
	struct i2c_client *client = v4l2_get_subdevdata(&ov13850->sd);
	u8 buf[6];
	int ret;

	if (len > 4)
		return -EINVAL;

	put_unaligned_be16(reg, buf);
	put_unaligned_be32(val << (8 * (4 - len)), buf + 2);

	ret = i2c_master_send(client, buf, len + 2);
	if (ret != len + 2)
		return ret < 0 ? ret : -EIO;

	return 0;
}

static int ov13850_write_reg_list(struct ov13850 *ov13850,
				  const struct ov13850_reg *regs, u32 count)
{
	struct i2c_client *client = v4l2_get_subdevdata(&ov13850->sd);
	u32 i;
	int ret;

	for (i = 0; i < count; i++) {
		ret = ov13850_write_reg(ov13850, regs[i].addr, 1, regs[i].val);
		if (ret) {
			dev_err_ratelimited(&client->dev,
					    "write reg 0x%04x failed: %d\n",
					    regs[i].addr, ret);
			return ret;
		}
		if (regs[i].addr == OV13850_REG_SOFTWARE_RST)
			usleep_range(5000, 6000);
	}

	return 0;
}

static int ov13850_identify_module(struct ov13850 *ov13850)
{
	struct i2c_client *client = v4l2_get_subdevdata(&ov13850->sd);
	u32 val = 0, rev = 0;
	int ret;

	if (ov13850->identified)
		return 0;

	ret = ov13850_read_reg(ov13850, OV13850_REG_CHIP_ID, 2, &val);
	if (ret) {
		dev_err(&client->dev, "failed to read chip id: %d\n", ret);
		return ret;
	}

	if (val != OV13850_CHIP_ID) {
		dev_err(&client->dev, "chip id mismatch: 0x%04x != 0x%04x\n",
			OV13850_CHIP_ID, val);
		return -ENXIO;
	}

	ret = ov13850_read_reg(ov13850, OV13850_REG_REVISION, 1, &rev);
	if (ret) {
		dev_err(&client->dev, "failed to read revision: %d\n", ret);
		return ret;
	}

	ov13850->is_r1a = (rev == OV13850_REV_R1A);
	ov13850->identified = true;

	dev_info(&client->dev, "OV13850 chip id 0x%04x rev 0x%02x (%s)\n",
		 val, rev, ov13850->is_r1a ? "R1A" : "R2A");

	return 0;
}

static int ov13850_write_digital_gain(struct ov13850 *ov13850, u32 d_gain)
{
	int ret;

	ret = ov13850_write_reg(ov13850, OV13850_REG_DGTL_GAIN_R, 2, d_gain);
	if (ret)
		return ret;

	ret = ov13850_write_reg(ov13850, OV13850_REG_DGTL_GAIN_G, 2, d_gain);
	if (ret)
		return ret;

	return ov13850_write_reg(ov13850, OV13850_REG_DGTL_GAIN_B, 2, d_gain);
}

static int ov13850_group_hold_begin(struct ov13850 *ov13850)
{
	return ov13850_write_reg(ov13850, OV13850_REG_GROUP_HOLD, 1, 0x00);
}

static int ov13850_group_hold_end(struct ov13850 *ov13850)
{
	int ret;

	ret = ov13850_write_reg(ov13850, OV13850_REG_GROUP_HOLD, 1, 0x10);
	if (ret)
		return ret;

	return ov13850_write_reg(ov13850, OV13850_REG_GROUP_HOLD, 1, 0xa0);
}

static int ov13850_set_frame_sync_ctrls(struct ov13850 *ov13850)
{
	int ret;

	ret = ov13850_group_hold_begin(ov13850);
	if (ret)
		return ret;

	if (ov13850->exposure->is_new) {
		ret = ov13850_write_reg(ov13850, OV13850_REG_EXPOSURE, 3,
					(u32)ov13850->exposure->val << 4);
		if (ret)
			return ret;
	}

	if (ov13850->analogue_gain->is_new) {
		ret = ov13850_write_reg(ov13850, OV13850_REG_ANALOGUE_GAIN, 2,
					clamp_t(u32, ov13850->analogue_gain->val >> 3,
						0x10, 0xf8));
		if (ret)
			return ret;
	}

	if (ov13850->digital_gain->is_new) {
		ret = ov13850_write_digital_gain(ov13850,
						 ov13850->digital_gain->val);
		if (ret)
			return ret;
	}

	return ov13850_group_hold_end(ov13850);
}

static int ov13850_set_ctrl(struct v4l2_ctrl *ctrl)
{
	struct ov13850 *ov13850 = container_of(ctrl->handler,
					       struct ov13850, ctrl_handler);
	struct i2c_client *client = v4l2_get_subdevdata(&ov13850->sd);
	s64 max;
	int ret = 0;

	if (ctrl->id == V4L2_CID_VBLANK) {
		max = ov13850->cur_mode->height + ctrl->val - 4;
		__v4l2_ctrl_modify_range(ov13850->exposure,
					 ov13850->exposure->minimum,
					 max, ov13850->exposure->step,
					 min_t(s64, ov13850->exposure->val, max));
	}

	if (!pm_runtime_get_if_in_use(&client->dev))
		return 0;

	switch (ctrl->id) {
	case V4L2_CID_EXPOSURE:
		ret = ov13850_set_frame_sync_ctrls(ov13850);
		break;
	case V4L2_CID_VBLANK:
		ret = ov13850_group_hold_begin(ov13850);
		if (ret)
			break;
		ret = ov13850_write_reg(ov13850, OV13850_REG_VTS, 2,
					ov13850->cur_mode->height + ctrl->val);
		if (ret)
			break;
		ret = ov13850_group_hold_end(ov13850);
		break;
	case V4L2_CID_TEST_PATTERN:
		ret = ov13850_write_reg(ov13850, OV13850_REG_TEST_PATTERN,
					1, ov13850_test_pattern_val[ctrl->val]);
		break;
	case V4L2_CID_HBLANK:
	case V4L2_CID_LINK_FREQ:
	case V4L2_CID_PIXEL_RATE:
		ret = 0;
		break;
	default:
		ret = -EINVAL;
		break;
	}

	pm_runtime_put(&client->dev);
	return ret;
}

static const struct v4l2_ctrl_ops ov13850_ctrl_ops = {
	.s_ctrl = ov13850_set_ctrl,
};

static int ov13850_init_controls(struct ov13850 *ov13850)
{
	struct i2c_client *client = v4l2_get_subdevdata(&ov13850->sd);
	struct v4l2_ctrl_handler *ctrl_hdlr = &ov13850->ctrl_handler;
	struct v4l2_fwnode_device_properties props;
	unsigned int lanes_count = ov13850->endpoint.bus.mipi_csi2.num_data_lanes;
	s64 mipi_pixel_rate, vblank_def, vblank_min, vblank_max, hblank, exp_max;
	int ret;

	ret = v4l2_ctrl_handler_init(ctrl_hdlr, 10);
	if (ret)
		return ret;

	ctrl_hdlr->lock = &ov13850->mutex;

	ov13850->link_freq = v4l2_ctrl_new_int_menu(ctrl_hdlr, &ov13850_ctrl_ops,
						    V4L2_CID_LINK_FREQ,
						    ARRAY_SIZE(link_freq_menu_items) - 1,
						    0, link_freq_menu_items);
	if (ov13850->link_freq)
		ov13850->link_freq->flags |= V4L2_CTRL_FLAG_READ_ONLY;

	mipi_pixel_rate = div_s64(link_freq_menu_items[ov13850->cur_mode->link_freq_index] *
				  2 * lanes_count, 10);
	ov13850->pixel_rate = v4l2_ctrl_new_std(ctrl_hdlr, &ov13850_ctrl_ops,
						V4L2_CID_PIXEL_RATE,
						div_s64(link_freq_menu_items[1] * 2 * lanes_count, 10),
						div_s64(link_freq_menu_items[0] * 2 * lanes_count, 10),
						1, mipi_pixel_rate);
	if (ov13850->pixel_rate)
		ov13850->pixel_rate->flags |= V4L2_CTRL_FLAG_READ_ONLY;

	vblank_max = OV13850_VTS_MAX - ov13850->cur_mode->height;
	vblank_def = ov13850->cur_mode->vts_def - ov13850->cur_mode->height;
	vblank_min = ov13850->cur_mode->vts_min - ov13850->cur_mode->height;
	ov13850->vblank = v4l2_ctrl_new_std(ctrl_hdlr, &ov13850_ctrl_ops,
					    V4L2_CID_VBLANK,
					    vblank_min, vblank_max, 1, vblank_def);

	hblank = ov13850_mode_hts(ov13850, ov13850->cur_mode) - ov13850->cur_mode->width;
	ov13850->hblank = v4l2_ctrl_new_std(ctrl_hdlr, &ov13850_ctrl_ops,
					    V4L2_CID_HBLANK,
					    hblank, hblank, 1, hblank);
	if (ov13850->hblank)
		ov13850->hblank->flags |= V4L2_CTRL_FLAG_READ_ONLY;

	ov13850->analogue_gain = v4l2_ctrl_new_std(ctrl_hdlr, &ov13850_ctrl_ops,
						   V4L2_CID_ANALOGUE_GAIN,
						   OV13850_ANA_GAIN_MIN,
						   OV13850_ANA_GAIN_MAX,
						   OV13850_ANA_GAIN_STEP,
						   OV13850_ANA_GAIN_DEFAULT);

	ov13850->digital_gain = v4l2_ctrl_new_std(ctrl_hdlr, &ov13850_ctrl_ops,
						  V4L2_CID_DIGITAL_GAIN,
						  OV13850_DGTL_GAIN_MIN,
						  OV13850_DGTL_GAIN_MAX,
						  OV13850_DGTL_GAIN_STEP,
						  OV13850_DGTL_GAIN_DEFAULT);

	exp_max = ov13850->cur_mode->vts_def - 4;
	ov13850->exposure = v4l2_ctrl_new_std(ctrl_hdlr, &ov13850_ctrl_ops,
					      V4L2_CID_EXPOSURE,
					      OV13850_EXPOSURE_MIN, exp_max,
					      OV13850_EXPOSURE_STEP, exp_max);

	v4l2_ctrl_new_std_menu_items(ctrl_hdlr, &ov13850_ctrl_ops,
				     V4L2_CID_TEST_PATTERN,
				     ARRAY_SIZE(ov13850_test_pattern_menu) - 1,
				     0, 0, ov13850_test_pattern_menu);

	if (ctrl_hdlr->error) {
		ret = ctrl_hdlr->error;
		goto err_free;
	}

	ov13850->frame_sync_cluster[0] = ov13850->exposure;
	ov13850->frame_sync_cluster[1] = ov13850->analogue_gain;
	ov13850->frame_sync_cluster[2] = ov13850->digital_gain;
	v4l2_ctrl_cluster(ARRAY_SIZE(ov13850->frame_sync_cluster),
			  ov13850->frame_sync_cluster);

	ret = v4l2_fwnode_device_parse(&client->dev, &props);
	if (ret)
		goto err_free;

	ret = v4l2_ctrl_new_fwnode_properties(ctrl_hdlr, &ov13850_ctrl_ops, &props);
	if (ret)
		goto err_free;

	ov13850->sd.ctrl_handler = ctrl_hdlr;
	return 0;

err_free:
	v4l2_ctrl_handler_free(ctrl_hdlr);
	return ret;
}

static void ov13850_update_pad_format(const struct ov13850_mode *mode,
				      struct v4l2_subdev_format *fmt)
{
	fmt->format.width = mode->width;
	fmt->format.height = mode->height;
	fmt->format.code = MEDIA_BUS_FMT_SBGGR10_1X10;
	fmt->format.field = V4L2_FIELD_NONE;
	fmt->format.colorspace = V4L2_COLORSPACE_RAW;
	fmt->format.ycbcr_enc = V4L2_MAP_YCBCR_ENC_DEFAULT(V4L2_COLORSPACE_RAW);
	fmt->format.quantization = V4L2_QUANTIZATION_FULL_RANGE;
	fmt->format.xfer_func = V4L2_MAP_XFER_FUNC_DEFAULT(V4L2_COLORSPACE_RAW);
}

static int ov13850_init_state(struct v4l2_subdev *sd,
			      struct v4l2_subdev_state *state)
{
	struct v4l2_mbus_framefmt *fmt = v4l2_subdev_state_get_format(state, 0);
	struct v4l2_rect *crop = v4l2_subdev_state_get_crop(state, 0);
	struct v4l2_subdev_format sfmt = {
		.which = V4L2_SUBDEV_FORMAT_TRY,
		.pad = 0,
	};

	ov13850_update_pad_format(&supported_modes[0], &sfmt);
	*fmt = sfmt.format;
	*crop = supported_modes[0].analog_crop;

	return 0;
}

static int ov13850_enum_mbus_code(struct v4l2_subdev *sd,
				   struct v4l2_subdev_state *sd_state,
				   struct v4l2_subdev_mbus_code_enum *code)
{
	if (code->index > 0)
		return -EINVAL;

	code->code = MEDIA_BUS_FMT_SBGGR10_1X10;
	return 0;
}

static int ov13850_enum_frame_size(struct v4l2_subdev *sd,
				   struct v4l2_subdev_state *sd_state,
				   struct v4l2_subdev_frame_size_enum *fse)
{
	if (fse->index >= ARRAY_SIZE(supported_modes))
		return -EINVAL;

	if (fse->code != MEDIA_BUS_FMT_SBGGR10_1X10)
		return -EINVAL;

	fse->min_width = supported_modes[fse->index].width;
	fse->max_width = fse->min_width;
	fse->min_height = supported_modes[fse->index].height;
	fse->max_height = fse->min_height;

	return 0;
}

static int ov13850_get_pad_format(struct v4l2_subdev *sd,
				  struct v4l2_subdev_state *sd_state,
				  struct v4l2_subdev_format *fmt)
{
	struct ov13850 *ov13850 = to_ov13850(sd);

	mutex_lock(&ov13850->mutex);
	if (fmt->which == V4L2_SUBDEV_FORMAT_TRY)
		fmt->format = *v4l2_subdev_state_get_format(sd_state, fmt->pad);
	else
		ov13850_update_pad_format(ov13850->cur_mode, fmt);
	mutex_unlock(&ov13850->mutex);

	return 0;
}

static int ov13850_set_pad_format(struct v4l2_subdev *sd,
				  struct v4l2_subdev_state *sd_state,
				  struct v4l2_subdev_format *fmt)
{
	struct ov13850 *ov13850 = to_ov13850(sd);
	unsigned int lanes_count = ov13850->endpoint.bus.mipi_csi2.num_data_lanes;
	const struct ov13850_mode *mode;
	s64 link_freq, mipi_pixel_rate;
	s32 vblank_def, hblank;

	mutex_lock(&ov13850->mutex);

	mode = v4l2_find_nearest_size(supported_modes,
				      ARRAY_SIZE(supported_modes),
				      width, height,
				      fmt->format.width, fmt->format.height);
	ov13850_update_pad_format(mode, fmt);

	if (fmt->which == V4L2_SUBDEV_FORMAT_TRY) {
		*v4l2_subdev_state_get_format(sd_state, fmt->pad) = fmt->format;
		*v4l2_subdev_state_get_crop(sd_state, fmt->pad) = mode->analog_crop;
	} else {
		ov13850->cur_mode = mode;
		__v4l2_ctrl_s_ctrl(ov13850->link_freq, mode->link_freq_index);

		link_freq = link_freq_menu_items[mode->link_freq_index];
		mipi_pixel_rate = div_s64(link_freq * 2 * lanes_count, 10);
		__v4l2_ctrl_s_ctrl_int64(ov13850->pixel_rate, mipi_pixel_rate);

		vblank_def = mode->vts_def - mode->height;
		__v4l2_ctrl_modify_range(ov13850->vblank,
					 mode->vts_min - mode->height,
					 OV13850_VTS_MAX - mode->height,
					 1, vblank_def);
		__v4l2_ctrl_s_ctrl(ov13850->vblank, vblank_def);

		hblank = ov13850_mode_hts(ov13850, mode) - mode->width;
		__v4l2_ctrl_modify_range(ov13850->hblank, hblank, hblank, 1, hblank);
	}

	mutex_unlock(&ov13850->mutex);
	return 0;
}

static int ov13850_get_selection(struct v4l2_subdev *sd,
				 struct v4l2_subdev_state *state,
				 struct v4l2_subdev_selection *sel)
{
	struct ov13850 *ov13850 = to_ov13850(sd);

	switch (sel->target) {
	case V4L2_SEL_TGT_CROP:
		mutex_lock(&ov13850->mutex);
		if (sel->which == V4L2_SUBDEV_FORMAT_TRY)
			sel->r = *v4l2_subdev_state_get_crop(state, sel->pad);
		else
			sel->r = ov13850->cur_mode->analog_crop;
		mutex_unlock(&ov13850->mutex);
		break;
	case V4L2_SEL_TGT_NATIVE_SIZE:
	case V4L2_SEL_TGT_CROP_BOUNDS:
		sel->r.top = 0;
		sel->r.left = 0;
		sel->r.width = OV13850_NATIVE_WIDTH;
		sel->r.height = OV13850_NATIVE_HEIGHT;
		break;
	case V4L2_SEL_TGT_CROP_DEFAULT:
		sel->r = supported_modes[0].analog_crop;
		break;
	default:
		return -EINVAL;
	}

	return 0;
}

static int ov13850_get_skip_frames(struct v4l2_subdev *sd, u32 *frames)
{
	*frames = OV13850_NUM_OF_SKIP_FRAMES;
	return 0;
}

static int ov13850_start_streaming(struct ov13850 *ov13850)
{
	const struct ov13850_reg *regs;
	u32 count;
	int ret;

	ret = ov13850_identify_module(ov13850);
	if (ret)
		return ret;

	if (ov13850->is_r1a) {
		regs = ov13850->cur_mode->r1a_regs;
		count = ov13850->cur_mode->nr_r1a_regs;
	} else {
		regs = ov13850->cur_mode->r2a_regs;
		count = ov13850->cur_mode->nr_r2a_regs;
	}

	ret = ov13850_write_reg_list(ov13850, regs, count);
	if (ret)
		return ret;

	ret = __v4l2_ctrl_handler_setup(ov13850->sd.ctrl_handler);
	if (ret)
		return ret;

	ret = ov13850_write_reg(ov13850, OV13850_REG_MODE_SELECT,
				1, OV13850_MODE_STREAMING);
	if (!ret)
		ov13850->streaming = true;
	return ret;
}

static int ov13850_stop_streaming(struct ov13850 *ov13850)
{
	struct i2c_client *client = v4l2_get_subdevdata(&ov13850->sd);
	int ret;

	ov13850->streaming = false;
	ret = ov13850_write_reg(ov13850, OV13850_REG_MODE_SELECT,
				1, OV13850_MODE_STANDBY);
	if (ret)
		dev_err(&client->dev, "failed to stop stream: %d\n", ret);

	return 0;
}

static int ov13850_set_stream(struct v4l2_subdev *sd, int enable)
{
	struct ov13850 *ov13850 = to_ov13850(sd);
	struct i2c_client *client = v4l2_get_subdevdata(sd);
	int ret = 0;

	mutex_lock(&ov13850->mutex);
	if (enable) {
		ret = pm_runtime_resume_and_get(&client->dev);
		if (ret < 0)
			goto unlock;

		ret = ov13850_start_streaming(ov13850);
		if (ret)
			pm_runtime_put(&client->dev);
	} else {
		ov13850_stop_streaming(ov13850);
		pm_runtime_put(&client->dev);
	}

unlock:
	mutex_unlock(&ov13850->mutex);
	return ret;
}

static int ov13850_power_on(struct device *dev)
{
	struct i2c_client *client = to_i2c_client(dev);
	struct v4l2_subdev *sd = i2c_get_clientdata(client);
	struct ov13850 *ov13850 = to_ov13850(sd);
	int ret;

	ret = regulator_bulk_enable(OV13850_NUM_SUPPLIES, ov13850->supplies);
	if (ret) {
		dev_err(dev, "failed to enable regulators: %d\n", ret);
		return ret;
	}

	ret = clk_prepare_enable(ov13850->xvclk);
	if (ret) {
		dev_err(dev, "failed to enable xvclk: %d\n", ret);
		regulator_bulk_disable(OV13850_NUM_SUPPLIES, ov13850->supplies);
		return ret;
	}

	usleep_range(2000, 2500);
	gpiod_set_value_cansleep(ov13850->reset_gpio, 0);
	usleep_range(1000, 1500);
	gpiod_set_value_cansleep(ov13850->pwdn_gpio, 0);
	usleep_range(5000, 6000);

	return 0;
}

static int ov13850_power_off(struct device *dev)
{
	struct i2c_client *client = to_i2c_client(dev);
	struct v4l2_subdev *sd = i2c_get_clientdata(client);
	struct ov13850 *ov13850 = to_ov13850(sd);

	gpiod_set_value_cansleep(ov13850->pwdn_gpio, 1);
	gpiod_set_value_cansleep(ov13850->reset_gpio, 1);
	clk_disable_unprepare(ov13850->xvclk);
	regulator_bulk_disable(OV13850_NUM_SUPPLIES, ov13850->supplies);

	return 0;
}

static const struct v4l2_subdev_core_ops ov13850_core_ops = {
	.log_status = v4l2_ctrl_subdev_log_status,
	.subscribe_event = v4l2_ctrl_subdev_subscribe_event,
	.unsubscribe_event = v4l2_event_subdev_unsubscribe,
};

static const struct v4l2_subdev_video_ops ov13850_video_ops = {
	.s_stream = ov13850_set_stream,
};

static const struct v4l2_subdev_pad_ops ov13850_pad_ops = {
	.enum_mbus_code = ov13850_enum_mbus_code,
	.enum_frame_size = ov13850_enum_frame_size,
	.get_fmt = ov13850_get_pad_format,
	.set_fmt = ov13850_set_pad_format,
	.get_selection = ov13850_get_selection,
	.set_selection = ov13850_get_selection,
};

static const struct v4l2_subdev_sensor_ops ov13850_sensor_ops = {
	.g_skip_frames = ov13850_get_skip_frames,
};

static const struct v4l2_subdev_ops ov13850_subdev_ops = {
	.core = &ov13850_core_ops,
	.video = &ov13850_video_ops,
	.pad = &ov13850_pad_ops,
	.sensor = &ov13850_sensor_ops,
};

static const struct v4l2_subdev_internal_ops ov13850_internal_ops = {
	.init_state = ov13850_init_state,
};

static const struct media_entity_operations ov13850_subdev_entity_ops = {
	.link_validate = v4l2_subdev_link_validate,
};

static int ov13850_probe(struct i2c_client *client)
{
	struct fwnode_handle *handle;
	struct ov13850 *ov13850;
	unsigned int i;
	u32 input_clk = 0;
	int ret;

	ov13850 = devm_kzalloc(&client->dev, sizeof(*ov13850), GFP_KERNEL);
	if (!ov13850)
		return -ENOMEM;

	ov13850->xvclk = devm_clk_get_optional(&client->dev, NULL);
	if (IS_ERR(ov13850->xvclk))
		return dev_err_probe(&client->dev, PTR_ERR(ov13850->xvclk),
				     "failed to get xvclk\n");
	if (!ov13850->xvclk) {
		ov13850->xvclk = devm_clk_get_optional(&client->dev, "tps68470-clk");
		if (IS_ERR(ov13850->xvclk))
			return dev_err_probe(&client->dev, PTR_ERR(ov13850->xvclk),
					     "failed to get tps68470-clk\n");
	}

	if (ov13850->xvclk) {
		clk_set_rate(ov13850->xvclk, OV13850_XVCLK_FREQ);
		input_clk = clk_get_rate(ov13850->xvclk);
	} else {
		device_property_read_u32(&client->dev, "clock-frequency", &input_clk);
	}

	if (input_clk != OV13850_XVCLK_FREQ)
		return dev_err_probe(&client->dev, -EINVAL,
				     "unexpected clock frequency %u\n", input_clk);

	v4l2_i2c_subdev_init(&ov13850->sd, client, &ov13850_subdev_ops);
	snprintf(ov13850->sd.name, sizeof(ov13850->sd.name), "ov13858 %d-%04x",
		 i2c_adapter_id(client->adapter), client->addr);
	ov13850->sd.internal_ops = &ov13850_internal_ops;

	for (i = 0; i < OV13850_NUM_SUPPLIES; i++)
		ov13850->supplies[i].supply = ov13850_supply_names[i];

	ret = devm_regulator_bulk_get(&client->dev, OV13850_NUM_SUPPLIES,
				      ov13850->supplies);
	if (ret)
		return dev_err_probe(&client->dev, ret, "failed to get regulators\n");

	ov13850->reset_gpio = devm_gpiod_get(&client->dev, "reset", GPIOD_OUT_HIGH);
	if (IS_ERR(ov13850->reset_gpio))
		return dev_err_probe(&client->dev, PTR_ERR(ov13850->reset_gpio),
				     "failed to get reset gpio\n");

	ov13850->pwdn_gpio = devm_gpiod_get(&client->dev, "powerdown", GPIOD_OUT_HIGH);
	if (IS_ERR(ov13850->pwdn_gpio))
		return dev_err_probe(&client->dev, PTR_ERR(ov13850->pwdn_gpio),
				     "failed to get powerdown gpio\n");

	handle = fwnode_graph_get_next_endpoint(dev_fwnode(&client->dev), NULL);
	if (!handle)
		return dev_err_probe(&client->dev, -EPROBE_DEFER,
				     "waiting for fwnode graph endpoint\n");

	ov13850->endpoint.bus_type = V4L2_MBUS_CSI2_DPHY;
	ret = v4l2_fwnode_endpoint_alloc_parse(handle, &ov13850->endpoint);
	fwnode_handle_put(handle);
	if (ret)
		return dev_err_probe(&client->dev, ret, "failed to parse endpoint\n");

	if (ov13850->endpoint.bus.mipi_csi2.num_data_lanes != 4) {
		ret = dev_err_probe(&client->dev, -EINVAL,
				    "expected 4 CSI-2 lanes, got %u\n",
				    ov13850->endpoint.bus.mipi_csi2.num_data_lanes);
		goto err_endpoint;
	}

	ret = ov13850_power_on(&client->dev);
	if (ret)
		goto err_endpoint;

	ret = ov13850_identify_module(ov13850);
	if (ret)
		goto err_power_off;

	mutex_init(&ov13850->mutex);
	ov13850->cur_mode = &supported_modes[0];

	ret = ov13850_init_controls(ov13850);
	if (ret)
		goto err_mutex;

	ov13850->sd.flags |= V4L2_SUBDEV_FL_HAS_DEVNODE |
			     V4L2_SUBDEV_FL_HAS_EVENTS;
	ov13850->sd.entity.ops = &ov13850_subdev_entity_ops;
	ov13850->sd.entity.function = MEDIA_ENT_F_CAM_SENSOR;

	ov13850->pad.flags = MEDIA_PAD_FL_SOURCE;
	ret = media_entity_pads_init(&ov13850->sd.entity, 1, &ov13850->pad);
	if (ret)
		goto err_ctrls;

	pm_runtime_set_active(&client->dev);
	pm_runtime_enable(&client->dev);

	ret = v4l2_async_register_subdev_sensor(&ov13850->sd);
	if (ret < 0) {
		dev_err_probe(&client->dev, ret, "failed to register sensor subdev\n");
		goto err_pm;
	}

	pm_runtime_idle(&client->dev);
	return 0;

err_pm:
	pm_runtime_disable(&client->dev);
	media_entity_cleanup(&ov13850->sd.entity);
err_ctrls:
	v4l2_ctrl_handler_free(ov13850->sd.ctrl_handler);
err_mutex:
	mutex_destroy(&ov13850->mutex);
err_power_off:
	ov13850_power_off(&client->dev);
err_endpoint:
	v4l2_fwnode_endpoint_free(&ov13850->endpoint);
	return ret;
}

static void ov13850_remove(struct i2c_client *client)
{
	struct v4l2_subdev *sd = i2c_get_clientdata(client);
	struct ov13850 *ov13850 = to_ov13850(sd);

	v4l2_async_unregister_subdev(sd);
	media_entity_cleanup(&sd->entity);
	v4l2_ctrl_handler_free(sd->ctrl_handler);
	mutex_destroy(&ov13850->mutex);

	pm_runtime_disable(&client->dev);
	if (!pm_runtime_status_suspended(&client->dev))
		ov13850_power_off(&client->dev);
	pm_runtime_set_suspended(&client->dev);

	v4l2_fwnode_endpoint_free(&ov13850->endpoint);
}

static const struct dev_pm_ops ov13850_pm_ops = {
	SET_SYSTEM_SLEEP_PM_OPS(pm_runtime_force_suspend,
				pm_runtime_force_resume)
	SET_RUNTIME_PM_OPS(ov13850_power_off, ov13850_power_on, NULL)
};

#ifdef CONFIG_ACPI
static const struct acpi_device_id ov13850_acpi_ids[] = {
	{ "OVTID850" },
	{ /* sentinel */ }
};
MODULE_DEVICE_TABLE(acpi, ov13850_acpi_ids);
#endif

static const struct of_device_id ov13850_of_ids[] = {
	{ .compatible = "ovti,ov13850" },
	{ /* sentinel */ }
};
MODULE_DEVICE_TABLE(of, ov13850_of_ids);

static struct i2c_driver ov13850_i2c_driver = {
	.driver = {
		.name = "ov13850",
		.pm = &ov13850_pm_ops,
		.acpi_match_table = ACPI_PTR(ov13850_acpi_ids),
		.of_match_table = ov13850_of_ids,
	},
	.probe = ov13850_probe,
	.remove = ov13850_remove,
};

module_i2c_driver(ov13850_i2c_driver);

MODULE_DESCRIPTION("OmniVision OV13850 sensor driver");
MODULE_LICENSE("GPL");
