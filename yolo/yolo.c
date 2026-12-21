// 只处理 /analyze 接口的请求参数与返回字段。
#include "yolo.h"
#include "../http/http_client.h"
#include <cjson/cJSON.h>
#include <glib.h>
#include <stdio.h>
#include <string.h>

// 两种图片来源共用同一个 FastAPI 接口和文件字段。
static const char detect_url[] = "http://127.0.0.1:8000/analyze";
static const char image_field[] = "file";

/**
 * @brief 统一解析两种上传方式的响应，接管并释放 HTTP 返回的字符串。
 * @param body HTTP 响应正文，通信失败时为 NULL。调用后无需再释放。
 * @param result 已由识别入口检查过的输出结构体
 * @return 0 表示已填好结果，-1 表示请求失败或响应异常。
 */
static int parse_yolo_result(char *body, YoloResult *result)
{
    // ① 请求失败时没有正文。解析成功后 JSON 树有自己的副本，可以释放原文。
    if (!body)
        return -1;

    cJSON *root = cJSON_Parse(body);
    g_free(body);
    if (!root) {
        fprintf(stderr, "识别服务未返回有效 JSON\n");
        return -1;
    }

    // ② 按字段名查找节点。下面四个指针都指向 root 管理的内存。
    int rc = -1;
    const cJSON *code = cJSON_GetObjectItemCaseSensitive(root, "code");
    const cJSON *name = cJSON_GetObjectItemCaseSensitive(root, "disease");
    const cJSON *score = cJSON_GetObjectItemCaseSensitive(root, "confidence");
    const cJSON *image = cJSON_GetObjectItemCaseSensitive(root, "image_base64");

    // ③ 全部字段通过检查后再写回，避免失败时留下半份结果。
    if (cJSON_IsNumber(code) && code->valuedouble == 1 &&
        cJSON_IsString(name) && strlen(name->valuestring) < sizeof(result->disease) &&
        cJSON_IsNumber(score) && score->valuedouble >= 0 && score->valuedouble <= 1 &&
        cJSON_IsString(image) && image->valuestring[0]) {

        // ④ disease 自带数组空间，image_base64 需要单独复制，才能在释放 root 后使用。
        result->code = 1;
        strcpy(result->disease, name->valuestring);
        result->confidence = (float)score->valuedouble;
        result->image_base64 = g_strdup(image->valuestring);
        rc = 0;
    } else {
        fprintf(stderr, "识别失败或返回字段不符合约定\n");
    }

    // ⑤ 释放本次解析创建的 JSON 树，结果副本留给调用者。
    cJSON_Delete(root);
    return rc;
}

/**
 * @brief 将一张叶片图片上传到本机 FastAPI 服务，等待 YOLO 完成识别，
 *        再把响应中的状态码、类别、置信度和标注图填入调用者的 result。
 *
 * @param image_path 输入参数，指向本地原图的文件路径。
 * @param result     输出参数，传入结构体地址，首次使用前用 {0} 初始化。
 * @return 0 表示请求成功且结果已填好，不能据此判断是否检测到病害。
 *         -1 表示参数无效、请求失败或返回数据异常。
 *
 * @note 本函数同步等待响应。标注图以 Base64 字符串保留，不在这里写入文件。
 *       调用者用完结果后调用 yolo_result_free()，再复用同一个结构体。
 */
int yolo_detect(const char *image_path, YoloResult *result)
{
    // ① 检查路径和输出参数。若上次的图片还没释放，直接覆盖指针会造成内存泄漏。
    if (!image_path || !*image_path || !result || result->image_base64)
        return -1;

    // ② 以服务端要求的表单字段名 file 上传图片，body 接收完整的 JSON 字符串。
    char *body = http_post_file(detect_url, image_field, image_path);

    // ③ 解析函数负责释放 body，并把识别结果写回 result。
    return parse_yolo_result(body, result);
}

/**
 * @brief 将内存中的 JPEG 交给 YOLO 识别，等待结果。这里不依赖摄像头模块。
 * @param data 原图首地址，函数返回后由调用者决定保存还是释放原图。
 * @param size 原图实际字节数
 * @param result 接收类别、置信度和标注图，首次使用前用 {0} 初始化。
 * @return 0 表示成功取得结果，不一定有病害。参数、通信或解析失败返回 -1。
 */
int yolo_detect_buffer(const unsigned char *data, size_t size, YoloResult *result)
{
    // ① 拒绝空图片，也不能覆盖尚未释放的上一次标注图。
    if (!data || !size || !result || result->image_base64)
        return -1;

    // ② 用实际长度上传整张图片，等待服务端返回完整 JSON。
    char *body = http_post_buffer(detect_url, image_field, data, size);

    // ③ 与文件识别共用解析逻辑。用完标注图后，调用者应调用 yolo_result_free()。
    return parse_yolo_result(body, result);
}

/**
 * @brief 释放本次识别的标注图字符串，清空结果，方便下次识别复用。
 * @param result 调用者持有的已初始化结构体地址，传入 NULL 时不做操作。
 */
void yolo_result_free(YoloResult *result)
{
    if (result) {
        // ① 只有 image_base64 由 g_strdup 单独申请。disease 数组属于结构体本身。
        g_free(result->image_base64);

        // ② 释放后再清零，既防止指针悬空，也避免下次误用上次的类别和置信度。
        *result = (YoloResult){0};
    }
}
