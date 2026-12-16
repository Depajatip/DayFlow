
// =====================================
// DATA AKTIVITAS DAN TUGAS
// =====================================

let activities = [];
let tasks = [];
const apiBaseUrl = window.DAYFLOW_API_BASE_URL;
const userSessionKey = "dayflow-user-session";
let userSession = null;

try {
    userSession = JSON.parse(localStorage.getItem(userSessionKey));
} catch (error) {
    localStorage.removeItem(userSessionKey);
}

if (!userSession || !userSession.token || !userSession.user ||
    userSession.user.role !== "user") {
    localStorage.removeItem(userSessionKey);
    window.location.replace("auth.html");
}

async function userApiRequest(path, options) {
    let response;
    try {
        response = await fetch(apiBaseUrl + path, {
            ...options,
            headers: {
                ...(options && options.headers ? options.headers : {}),
                Authorization: "Bearer " + userSession.token
            }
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

    if (response.status === 401) {
        localStorage.removeItem(userSessionKey);
        window.location.replace("auth.html");
        const error = new Error("Sesi berakhir. Silakan masuk kembali.");
        error.status = 401;
        throw error;
    }
    if (!response.ok) {
        throw new Error(result.error || "Permintaan gagal.");
    }
    return result;
}

function showApiError(error) {
    console.error(error);
    if (error.status !== 401) {
        alert(error.message);
    }
}


// =====================================
// NAVIGASI ANTAR HALAMAN
// =====================================

const navLinks = document.querySelectorAll(".nav-link");
const pages = document.querySelectorAll(".page");

const sidebar = document.querySelector(".sidebar");
const mobileMenuToggle = document.getElementById("mobile-menu-toggle");

function setMobileMenuOpen(isOpen) {
    sidebar.classList.toggle("menu-open", isOpen);
    mobileMenuToggle.setAttribute("aria-expanded", String(isOpen));
    mobileMenuToggle.setAttribute(
        "aria-label",
        isOpen ? "Tutup menu navigasi" : "Buka menu navigasi"
    );
}

mobileMenuToggle.addEventListener("click", function() {
    setMobileMenuOpen(mobileMenuToggle.getAttribute("aria-expanded") !== "true");
});

document.addEventListener("click", function(event) {
    if (!sidebar.contains(event.target)) {
        setMobileMenuOpen(false);
    }
});

document.addEventListener("keydown", function(event) {
    if (event.key === "Escape" && sidebar.classList.contains("menu-open")) {
        setMobileMenuOpen(false);
        mobileMenuToggle.focus();
    }
});

window.addEventListener("resize", function() {
    if (window.innerWidth > 800 && sidebar.classList.contains("menu-open")) {
        setMobileMenuOpen(false);
    }
});

const themeToggle = document.getElementById("theme-toggle");

if (localStorage.getItem("dayflow-theme") === "dark") {
    document.body.classList.add("dark-mode");
}

function updateThemeToggle() {
    const isDarkMode = document.body.classList.contains("dark-mode");
    themeToggle.setAttribute("aria-pressed", String(isDarkMode));
    themeToggle.setAttribute(
        "aria-label",
        isDarkMode ? "Aktifkan mode terang" : "Aktifkan mode gelap"
    );
    themeToggle.querySelector(".theme-icon").textContent =
        isDarkMode ? "☀" : "☾";
}

updateThemeToggle();

themeToggle.addEventListener("click", function() {
    document.body.classList.toggle("dark-mode");
    const isDarkMode = document.body.classList.contains("dark-mode");
    localStorage.setItem("dayflow-theme", isDarkMode ? "dark" : "light");
    updateThemeToggle();
});

navLinks.forEach(link => {
    link.addEventListener("click", function(event) {
        event.preventDefault();

        const targetPage = this.dataset.page;

        pages.forEach(page => {
            page.classList.remove("active");
        });

        document.getElementById(targetPage).classList.add("active");

        navLinks.forEach(nav => {
            nav.classList.remove("active");
        });

        this.classList.add("active");

        if (sidebar.classList.contains("menu-open")) {
            setMobileMenuOpen(false);
            if (window.innerWidth <= 800) {
                mobileMenuToggle.focus();
            }
        }
    });
});


// =====================================
// FORM TAMBAH AKTIVITAS
// =====================================

const activityForm = document.getElementById("activity-form");

activityForm.addEventListener("submit", async function(event) {
    event.preventDefault();

    const activity = {
        title: document.getElementById("activity-title").value.trim(),
        description: document.getElementById("activity-description").value.trim(),
        date: document.getElementById("activity-date").value,
        start: document.getElementById("activity-start").value,
        end: document.getElementById("activity-end").value
    };

    if (activity.start >= activity.end) {
        alert("Waktu selesai harus setelah waktu mulai!");
        return;
    }

    const overlap = activities.some(item => {
        return item.date === activity.date &&
            activity.start < item.end &&
            activity.end > item.start;
    });

    if (overlap) {
        alert("Jadwal aktivitas bertabrakan dengan aktivitas lain!");
        return;
    }

    try {
        const result = await userApiRequest("/api/activities", {
            method: "POST",
            headers: { "Content-Type": "application/json" },
            body: JSON.stringify(activity)
        });
        activities.push(result.activity);
        activityForm.reset();
        renderActivities();
        updateDashboard();
    } catch (error) {
        showApiError(error);
    }
});


// =====================================
// MENAMPILKAN AKTIVITAS
// =====================================

function renderActivities() {
    const container = document.getElementById("activity-list");

    if (activities.length === 0) {
        container.innerHTML = '<p class="empty-message">Belum ada aktivitas.</p>';
        return;
    }

    container.innerHTML = activities.map(activity => `
        <div class="data-item ${activity.status ? "completed" : ""}">
            <div>
                <h4>${escapeHTML(activity.title)}</h4>
                <p>${escapeHTML(activity.description)}</p>
                <p>${activity.date} | ${activity.start} - ${activity.end}</p>
                <p>Status: ${activity.status ? "Selesai" : "Belum Selesai"}</p>
            </div>

            <div class="item-actions">
                <button class="small-btn complete-btn"
                    onclick="toggleActivity(${activity.id})">
                    ${activity.status ? "Batalkan" : "Selesaikan"}
                </button>

                <button class="small-btn delete-btn"
                    onclick="deleteActivity(${activity.id})">
                    Hapus
                </button>
            </div>
        </div>
    `).join("");
}


// =====================================
// SELESAIKAN DAN HAPUS AKTIVITAS
// =====================================

async function toggleActivity(id) {
    const activity = activities.find(item => item.id === id);

    if (activity) {
        const status = activity.status ? 0 : 1;
        try {
            const result = await userApiRequest(
                "/api/activities/" + encodeURIComponent(id),
                {
                    method: "PUT",
                    headers: { "Content-Type": "application/json" },
                    body: JSON.stringify({
                        title: activity.title,
                        description: activity.description,
                        date: activity.date,
                        start: activity.start,
                        end: activity.end,
                        status: status
                    })
                }
            );
            if (!result.message) {
                throw new Error("Backend tidak mengonfirmasi perubahan aktivitas.");
            }
            activity.status = status;
        } catch (error) {
            showApiError(error);
            return;
        }
    }

    renderActivities();
    updateDashboard();
}

async function deleteActivity(id) {
    try {
        await userApiRequest(
            "/api/activities/" + encodeURIComponent(id),
            { method: "DELETE" }
        );
        activities = activities.filter(item => item.id !== id);
    } catch (error) {
        showApiError(error);
        return;
    }

    renderActivities();
    updateDashboard();
}


// =====================================
// FORM TAMBAH TUGAS
// =====================================

const taskForm = document.getElementById("task-form");

taskForm.addEventListener("submit", function(event) {
    event.preventDefault();

    const task = {
        id: Date.now(),
        title: document.getElementById("task-title").value.trim(),
        description: document.getElementById("task-description").value.trim(),
        deadline: document.getElementById("task-deadline").value,
        priority: document.getElementById("task-priority").value,
        status: 0
    };

    tasks.push(task);

    taskForm.reset();
    renderTasks();
    updateDashboard();
});


// =====================================
// MENAMPILKAN TUGAS
// =====================================

function renderTasks() {
    const container = document.getElementById("task-list");

    if (tasks.length === 0) {
        container.innerHTML = '<p class="empty-message">Belum ada tugas.</p>';
        return;
    }

    container.innerHTML = tasks.map(task => `
        <div class="data-item ${task.status ? "completed" : ""}">
            <div>
                <h4>${escapeHTML(task.title)}</h4>
                <p>${escapeHTML(task.description)}</p>
                <p>Deadline: ${task.deadline.replace("T", " ")}</p>
                <span class="priority ${task.priority}">
                    ${task.priority}
                </span>
                <p>Status: ${task.status ? "Selesai" : "Belum Selesai"}</p>
            </div>

            <div class="item-actions">
                <button class="small-btn complete-btn"
                    onclick="toggleTask(${task.id})">
                    ${task.status ? "Batalkan" : "Selesaikan"}
                </button>

                <button class="small-btn delete-btn"
                    onclick="deleteTask(${task.id})">
                    Hapus
                </button>
            </div>
        </div>
    `).join("");
}


// =====================================
// SELESAIKAN DAN HAPUS TUGAS
// =====================================

function toggleTask(id) {
    const task = tasks.find(item => item.id === id);

    if (task) {
        task.status = task.status ? 0 : 1;
    }

    renderTasks();
    updateDashboard();
}

function deleteTask(id) {
    tasks = tasks.filter(item => item.id !== id);

    renderTasks();
    updateDashboard();
}


// =====================================
// UPDATE DASHBOARD
// =====================================

function updateDashboard() {
    const completedTasks = tasks.filter(task => task.status === 1).length;

    const completedActivities =
        activities.filter(activity => activity.status === 1).length;

    const progress = activities.length === 0
        ? 0
        : Math.round((completedActivities / activities.length) * 100);

    document.getElementById("total-activities").textContent =
        activities.length;

    document.getElementById("total-tasks").textContent =
        tasks.length;

    document.getElementById("completed-tasks").textContent =
        completedTasks;

    document.getElementById("activity-progress").textContent =
        progress + "%";

    document.getElementById("recent-activities").innerHTML =
        activities.length
            ? activities.slice(-3).map(item =>
                `<p>${escapeHTML(item.title)} - ${item.date}</p>`
              ).join("")
            : '<p class="empty-message">Belum ada aktivitas.</p>';

    document.getElementById("upcoming-tasks").innerHTML =
        tasks.length
            ? tasks.slice(-3).map(item =>
                `<p>${escapeHTML(item.title)} - ${item.deadline.replace("T", " ")}</p>`
              ).join("")
            : '<p class="empty-message">Belum ada tugas.</p>';
}


// =====================================
// MENCEGAH HTML DARI INPUT PENGGUNA
// =====================================

function escapeHTML(value) {
    return String(value).replace(/[&<>"']/g, character => ({
        "&": "&amp;",
        "<": "&lt;",
        ">": "&gt;",
        '"': "&quot;",
        "'": "&#039;"
    })[character]);
}

async function loadActivities() {
    if (!userSession || userSession.user.role !== "user") {
        return;
    }
    try {
        const result = await userApiRequest("/api/activities", { method: "GET" });
        activities = result.activities;
        renderActivities();
        updateDashboard();
    } catch (error) {
        showApiError(error);
    }
}

if (userSession && userSession.user && userSession.user.role === "user") {
    const displayName = userSession.user.nama || "Pengguna DayFlow";
    document.getElementById("user-name").textContent = displayName;
    document.getElementById("profile-name").textContent = displayName;
    document.getElementById("profile-email").textContent =
        userSession.user.email || "";
}

document.getElementById("logout-btn").addEventListener("click", async function(event) {
    event.preventDefault();
    try {
        await userApiRequest("/api/logout", { method: "POST" });
    } catch (error) {
        if (error.status !== 401) {
            console.error(error);
        }
    }
    localStorage.removeItem(userSessionKey);
    window.location.replace("auth.html");
});

loadActivities();

console.log("DayFlow berhasil dijalankan!");
