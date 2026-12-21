import io
import base64
import cv2
import numpy as np
from fastapi import FastAPI, UploadFile, File
from fastapi.responses import JSONResponse
from ultralytics import YOLO

# 1. 初始化 FastAP I 应用
app = FastAPI()

# 2. 加载你的 YOLO 模型 (替换为你自己的 best.pt 路径)
model = YOLO("best.pt")


@app.post("/analyze")
async def analyze_image(file: UploadFile = File(...)):
    try:
        # 读取上传的图片文件
        contents = await file.read()
        nparr = np.frombuffer(contents, np.uint8)
        img = cv2.imdecode(nparr, cv2.IMREAD_COLOR)

        # 3. 使用 YOLO 进行预测
        results = model(img)

        # 提取结果 (这里假设只取置信度最高的一个框作为主要病害)
        disease_name = "健康"
        confidence = 0.0

        # 检查是否有检测到目标
        if len(results[0].boxes) > 0:
            # 获取第一个（通常是置信度最高的）检测框
            box = results[0].boxes[0]
            class_id = int(box.cls[0].item())
            # 获取类别名称 (YOLO 会自动把类别名称保存在 model.names 中)
            disease_name = model.names[class_id]
            confidence = float(box.conf[0].item())

        # 4. 获取画好框的图片，并转换为 Base64
        # results[0].plot() 会返回一个带有边界框和标签的 numpy 数组 (BGR 格式图像)
        annotated_img = results[0].plot()

        # 将图片编码为 JPEG 格式的字节流
        _, buffer = cv2.imencode('.jpg', annotated_img)
        # 转换为 Base64 字符串
        img_base64 = base64.b64encode(buffer).decode('utf-8')

        # 5. 返回与 Java 端 YoloResponse 对应的 JSON 格式
        return JSONResponse(content={
            "code": 1,
            "disease": disease_name,
            "confidence": round(confidence, 4),  # 保留4位小数
            "image_base64": img_base64
        })

    except Exception as e:
        print(f"Error processing image: {e}")
        return JSONResponse(content={
            "code": 0,
            "disease": "error",
            "confidence": 0.0,
            "image_base64": ""
        }, status_code=500)


if __name__ == "__main__":
    import uvicorn

    # 启动服务，运行在 8000 端口
    uvicorn.run(app, host="127.0.0.1", port=8000)