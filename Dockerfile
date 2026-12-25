# SmartLedger-C — Hugging Face Spaces（Docker SDK）
# 零第三方套件：基底映像只裝 Python，不需要 pip install 任何東西。
FROM python:3.12-slim

WORKDIR /app

# 只複製 App 本體（見 .dockerignore；機密與個人資料一律不進映像）
COPY web/ ./web/

# 帳目資料指向 HF 持久化磁碟（重啟不遺失）；埠號與 README_SPACE.md 的 app_port 一致
ENV SMARTLEDGER_DATA_DIR=/data
ENV PORT=8080

EXPOSE 8080

CMD ["python", "web/server.py"]