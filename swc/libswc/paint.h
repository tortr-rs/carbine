#ifndef SWC_PAINT_H
#define SWC_PAINT_H

#include <pixman.h>

/* Pixman's calls, with one difference: what is painted on the image of a frame
 * that gpu_begin() has opened is painted by the GPU, on that frame. */
#define pixman_image_composite32 paint_composite
#define pixman_image_fill_boxes paint_boxes
#define pixman_image_set_clip_region32 paint_set_clip
#define pixman_image_set_source_clipping paint_set_source_clipping
#define pixman_image_set_transform paint_set_transform
#define pixman_image_set_repeat paint_set_repeat

void
paint_composite(pixman_op_t op, pixman_image_t *src, pixman_image_t *mask,
                pixman_image_t *dst, int32_t src_x, int32_t src_y,
                int32_t mask_x, int32_t mask_y, int32_t x, int32_t y,
                int32_t width, int32_t height);
pixman_bool_t
paint_boxes(pixman_op_t op, pixman_image_t *dst, const pixman_color_t *color,
            int count, const pixman_box32_t *boxes);
pixman_bool_t
paint_set_clip(pixman_image_t *image, const pixman_region32_t *clip);
void
paint_set_source_clipping(pixman_image_t *image, pixman_bool_t on);
pixman_bool_t
paint_set_transform(pixman_image_t *image, const pixman_transform_t *t);
void
paint_set_repeat(pixman_image_t *image, pixman_repeat_t repeat);

#endif
