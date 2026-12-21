#pragma once
#include <stddef.h>
#include <time.h>
#include <linux/videodev2.h>

#define CAMERA_PATH "/dev/video0"  // USB摄像头视频采集设备节点
#define CAMERA_WIDTH 1920          // 单帧宽度，单位为像素
#define CAMERA_HEIGHT 1080         // 单帧高度，单位为像素
#define CAMERA_FORMAT V4L2_PIX_FMT_MJPEG  // 摄像头直接输出压缩的 JPEG 帧

// 单张图片由调用者持有，摄像头关闭后仍可使用。
typedef struct {
    unsigned char *data;  // JPEG 数据的首地址
    size_t size;          // 实际字节数
    unsigned int width;   // 驱动确认的像素宽度
    unsigned int height;  // 驱动确认的像素高度
} CameraImage;

/**
 * @brief 打开摄像头，拍摄一张 JPEG 到内存，然后关闭摄像头。
 * @param image 输出参数，首次使用前用 {0} 初始化，复用前先释放上次图片。
 * @return 0 成功，-1 失败。成功后用 camera_image_free() 释放图片。
 */
int camera_capture(CameraImage *image);

/**
 * @brief 将 JPEG 原图保存到指定路径，写入成功后替换同名文件。
 * @param path 文件路径，所在目录须已存在。
 * @param image 已采集的图片，保存后仍由调用者负责释放。
 * @return 0 保存成功，-1 参数无效或文件操作失败。
 */
int camera_save_image(const char *path, const CameraImage *image);

/**
 * @brief 释放图片数据并清空结构体。
 * @param image 已初始化的图片地址，允许传入 NULL。
 */
void camera_image_free(CameraImage *image);
