const localApiBaseUrl = "http://127.0.0.1:8080";
const tunnelApiBaseUrl = "https://r0v84mcc-8080.asse.devtunnels.ms";
const hostname = window.location.hostname.toLowerCase();

window.DAYFLOW_API_BASE_URL = hostname === "localhost" ||
    hostname === "127.0.0.1"
    ? localApiBaseUrl
    : hostname.endsWith(".devtunnels.ms")
        ? tunnelApiBaseUrl
        : localApiBaseUrl;
