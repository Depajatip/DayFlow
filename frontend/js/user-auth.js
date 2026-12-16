const loginMode = document.getElementById("login-mode");
const registerMode = document.getElementById("register-mode");
const loginForm = document.getElementById("login-form");
const registerForm = document.getElementById("register-form");
const authTitle = document.getElementById("auth-title");
const authDescription = document.getElementById("auth-description");
const authNotice = document.getElementById("auth-notice");
const authThemeToggle = document.getElementById("auth-theme-toggle");
const authThemeColor = document.querySelector('meta[name="theme-color"]');
const userSessionKey = "dayflow-user-session";
const apiBaseUrl = window.DAYFLOW_API_BASE_URL;

if (localStorage.getItem("dayflow-theme") === "dark") {
    document.body.classList.add("dark-mode");
}

function updateAuthThemeToggle() {
    const isDarkMode = document.body.classList.contains("dark-mode");
    authThemeToggle.setAttribute("aria-pressed", String(isDarkMode));
    authThemeToggle.setAttribute(
        "aria-label",
        isDarkMode ? "Aktifkan mode terang" : "Aktifkan mode gelap"
    );
    authThemeToggle.querySelector(".auth-theme-icon").textContent =
        isDarkMode ? "☀" : "☾";
    authThemeColor.setAttribute("content", isDarkMode ? "#0b1220" : "#eef6ff");
}

updateAuthThemeToggle();

authThemeToggle.addEventListener("click", function() {
    document.body.classList.toggle("dark-mode");
    const isDarkMode = document.body.classList.contains("dark-mode");
    localStorage.setItem("dayflow-theme", isDarkMode ? "dark" : "light");
    updateAuthThemeToggle();
});

function setAuthMode(mode) {
    const isRegisterMode = mode === "register";

    loginForm.hidden = isRegisterMode;
    registerForm.hidden = !isRegisterMode;
    loginMode.classList.toggle("active", !isRegisterMode);
    registerMode.classList.toggle("active", isRegisterMode);
    loginMode.setAttribute("aria-pressed", String(!isRegisterMode));
    registerMode.setAttribute("aria-pressed", String(isRegisterMode));
    authTitle.textContent = isRegisterMode
        ? "Mulai atur harimu"
        : "Selamat datang kembali";
    authDescription.textContent = isRegisterMode
        ? "Buat akun untuk merencanakan hari dengan lebih mudah."
        : "Masuk untuk melanjutkan perjalanan harianmu.";
    authNotice.hidden = true;
    authNotice.textContent = "";
}

loginMode.addEventListener("click", function() {
    setAuthMode("login");
});

registerMode.addEventListener("click", function() {
    setAuthMode("register");
});

document.querySelectorAll(".auth-password-toggle").forEach(button => {
    button.addEventListener("click", function() {
        const passwordInput = document.getElementById(
            this.dataset.passwordTarget
        );
        const isVisible = passwordInput.type === "text";

        passwordInput.type = isVisible ? "password" : "text";
        this.textContent = isVisible ? "Tampilkan" : "Sembunyikan";
        this.setAttribute("aria-pressed", String(!isVisible));
    });
});

const registerPassword = document.getElementById("register-password");
const registerPasswordConfirm =
    document.getElementById("register-password-confirm");

function validatePasswordConfirmation() {
    const doesNotMatch = registerPasswordConfirm.value &&
        registerPasswordConfirm.value !== registerPassword.value;
    registerPasswordConfirm.setCustomValidity(
        doesNotMatch ? "Kata sandi tidak sama." : ""
    );
}

registerPassword.addEventListener("input", validatePasswordConfirmation);
registerPasswordConfirm.addEventListener("input", validatePasswordConfirmation);

function showAuthMessage(message) {
    authNotice.textContent = message;
    authNotice.hidden = false;
}

async function submitAuthRequest(path, payload) {
    let response;
    try {
        response = await fetch(apiBaseUrl + path, {
            method: "POST",
            headers: { "Content-Type": "application/json" },
            body: JSON.stringify(payload)
        });
    } catch (error) {
        throw new Error("Tidak dapat menghubungi backend DayFlow.");
    }

    let result;
    try {
        result = await response.json();
    } catch (error) {
        throw new Error("Backend mengirim respons yang tidak valid.");
    }

    if (!response.ok) {
        throw new Error(result.error || "Autentikasi gagal.");
    }
    return result;
}

async function handleAuthSubmit(event, isRegister) {
    event.preventDefault();
    const form = event.currentTarget;
    const submitButton = form.querySelector('button[type="submit"]');
    submitButton.disabled = true;
    authNotice.hidden = true;

    const payload = isRegister
        ? {
            nama: document.getElementById("register-name").value.trim(),
            email: document.getElementById("register-email").value.trim(),
            password: document.getElementById("register-password").value
        }
        : {
            email: document.getElementById("login-email").value.trim(),
            password: document.getElementById("login-password").value
        };

    try {
        const result = await submitAuthRequest(
            isRegister ? "/api/register" : "/api/login",
            payload
        );
        if (!result.token || !result.user || result.user.role !== "user") {
            throw new Error("Akun ini tidak diizinkan masuk sebagai pengguna.");
        }

        localStorage.setItem(userSessionKey, JSON.stringify({
            token: result.token,
            user: result.user
        }));
        window.location.replace("index.html");
    } catch (error) {
        showAuthMessage(error.message);
    } finally {
        submitButton.disabled = false;
    }
}

loginForm.addEventListener("submit", function(event) {
    handleAuthSubmit(event, false);
});

registerForm.addEventListener("submit", function(event) {
    handleAuthSubmit(event, true);
});
