#pragma once
#include <stddef.h>

typedef struct {
    int code;            // 接口业务状态，1 表示请求处理成功
    char disease[128];   // 原接口返回的类别名称
    float confidence;    // 置信度，范围 0～1
    char *image_base64;  // 标注图的 Base64，归当前结果所有
} YoloResult;

/**
 * @brief 同步调用本机识别服务，保留标注图数据，不写文件。
 * @param image_path 原图路径
 * @param result 传入零初始化或已释放的结果，重复使用前先调用 yolo_result_free()
 * @return 0 成功，-1 参数、通信或响应异常。
 */
int yolo_detect(const char *image_path, YoloResult *result);

/**
 * @brief 直接识别内存中的 JPEG，同步等待本机服务返回，不保存原图。
 * @param data 原图地址，例如拍照得到的 image.data，仍由调用者管理
 * @param size 原图实际字节数，例如 image.size
 * @param result 首次使用前用 {0} 初始化，用完调用 yolo_result_free()
 * @return 0 表示成功取得识别结果，-1 表示参数、通信或响应异常。
 */
int yolo_detect_buffer(const unsigned char *data, size_t size, YoloResult *result);

/**
 * @brief 释放图片并清空结果，可重复调用。
 * @param result 待释放的识别结果
 */
void yolo_result_free(YoloResult *result);
