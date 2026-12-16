const adminSessionKey = "dayflow-admin-session";
const adminApiBaseUrl = window.DAYFLOW_API_BASE_URL;
const adminNotice = document.getElementById("admin-notice");
const adminSidebar = document.getElementById("admin-sidebar");
const adminMenuToggle = document.getElementById("admin-menu-toggle");
const adminThemeToggle = document.getElementById("admin-theme-toggle");
let adminSession = null;

try {
    adminSession = JSON.parse(localStorage.getItem(adminSessionKey));
} catch (error) {
    localStorage.removeItem(adminSessionKey);
}

function redirectToAdminLogin() {
    localStorage.removeItem(adminSessionKey);
    window.location.replace("admin-login.html");
}

function showAdminNotice(message) {
    adminNotice.textContent = message;
    adminNotice.hidden = false;
}

async function adminApiRequest(path, options) {
    let response;
    try {
        response = await fetch(adminApiBaseUrl + path, {
            ...options,
            headers: {
                ...(options && options.headers ? options.headers : {}),
                Authorization: "Bearer " + adminSession.token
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
        redirectToAdminLogin();
        const error = new Error("Sesi admin berakhir. Silakan login kembali.");
        error.status = 401;
        throw error;
    }
    if (!response.ok) {
        throw new Error(result.error || "Permintaan admin gagal.");
    }
    return result;
}

function reportAdminError(error) {
    console.error(error);
    if (error.status !== 401) {
        showAdminNotice(error.message);
    }
}

function updateAdminThemeToggle() {
    const isDark = document.body.classList.contains("dark-mode");
    adminThemeToggle.setAttribute("aria-pressed", String(isDark));
    adminThemeToggle.setAttribute(
        "aria-label",
        isDark ? "Aktifkan mode terang" : "Aktifkan mode gelap"
    );
    adminThemeToggle.querySelector(".theme-icon").textContent =
        isDark ? "☀" : "☾";
}

function setAdminMenuOpen(isOpen) {
    adminSidebar.classList.toggle("menu-open", isOpen);
    adminMenuToggle.setAttribute("aria-expanded", String(isOpen));
    adminMenuToggle.setAttribute(
        "aria-label",
        isOpen ? "Tutup navigasi admin" : "Buka navigasi admin"
    );
}

function showAdminPage(pageId, title, button) {
    document.querySelectorAll(".admin-panel").forEach(panel => {
        panel.classList.toggle("active", panel.id === pageId);
    });
    document.querySelectorAll(".admin-nav-link").forEach(link => {
        link.classList.toggle("active", link === button);
    });
    document.getElementById("admin-page-title").textContent = title;
    setAdminMenuOpen(false);

    if (pageId === "admin-users") {
        loadAdminUsers();
    } else if (pageId === "admin-activities") {
        loadAdminActivities();
    }
}

async function loadAdminStats() {
    try {
        const stats = await adminApiRequest("/api/admin/stats", { method: "GET" });
        document.getElementById("stat-users").textContent = stats.users;
        document.getElementById("stat-admins").textContent = stats.admins;
        document.getElementById("stat-activities").textContent = stats.activities;
    } catch (error) {
        reportAdminError(error);
    }
}

function appendEmptyRow(body, columns, message) {
    const row = document.createElement("tr");
    const cell = document.createElement("td");
    cell.colSpan = columns;
    cell.className = "admin-empty";
    cell.textContent = message;
    row.appendChild(cell);
    body.replaceChildren(row);
}

function createTextCell(value) {
    const cell = document.createElement("td");
    cell.textContent = value == null || value === "" ? "-" : String(value);
    return cell;
}

function renderAdminUsers(users) {
    const body = document.getElementById("admin-users-list");
    body.replaceChildren();
    if (!users.length) {
        appendEmptyRow(body, 5, "Belum ada pengguna.");
        return;
    }

    users.forEach(user => {
        const row = document.createElement("tr");
        row.appendChild(createTextCell(user.nama));
        row.appendChild(createTextCell(user.email));

        const roleCell = document.createElement("td");
        const roleSelect = document.createElement("select");
        roleSelect.setAttribute("aria-label", "Role " + user.nama);
        ["user", "admin"].forEach(role => {
            const option = document.createElement("option");
            option.value = role;
            option.textContent = role === "admin" ? "Admin" : "User";
            option.selected = user.role === role;
            roleSelect.appendChild(option);
        });
        if (Number(user.id) === Number(adminSession.user.id)) {
            roleSelect.disabled = true;
        }
        roleCell.appendChild(roleSelect);
        row.appendChild(roleCell);
        row.appendChild(createTextCell(user.created_at));

        const actionsCell = document.createElement("td");
        const actions = document.createElement("div");
        actions.className = "admin-row-actions";
        const saveButton = document.createElement("button");
        saveButton.type = "button";
        saveButton.className = "admin-save-role";
        saveButton.textContent = "Simpan";
        saveButton.dataset.userId = user.id;
        saveButton.disabled = roleSelect.disabled;
        const deleteButton = document.createElement("button");
        deleteButton.type = "button";
        deleteButton.className = "admin-delete-user";
        deleteButton.textContent = "Hapus";
        deleteButton.dataset.userId = user.id;
        deleteButton.disabled = Number(user.id) === Number(adminSession.user.id);
        actions.append(saveButton, deleteButton);
        actionsCell.appendChild(actions);
        row.appendChild(actionsCell);
        body.appendChild(row);
    });
}

async function loadAdminUsers() {
    try {
        const result = await adminApiRequest("/api/admin/users", { method: "GET" });
        renderAdminUsers(result.users);
    } catch (error) {
        reportAdminError(error);
    }
}

function renderAdminActivities(activities) {
    const body = document.getElementById("admin-activities-list");
    body.replaceChildren();
    if (!activities.length) {
        appendEmptyRow(body, 5, "Belum ada aktivitas pengguna.");
        return;
    }

    activities.forEach(activity => {
        const row = document.createElement("tr");
        row.appendChild(createTextCell(activity.nama));
        row.appendChild(createTextCell(activity.email));
        row.appendChild(createTextCell(activity.title));
        row.appendChild(createTextCell(
            activity.date + " | " + activity.start + " - " + activity.end
        ));
        row.appendChild(createTextCell(
            Number(activity.status) === 1 ? "Selesai" : "Belum selesai"
        ));
        body.appendChild(row);
    });
}

async function loadAdminActivities() {
    try {
        const result = await adminApiRequest(
            "/api/admin/activities",
            { method: "GET" }
        );
        renderAdminActivities(result.activities);
    } catch (error) {
        reportAdminError(error);
    }
}

document.querySelectorAll(".admin-nav-link").forEach(button => {
    button.addEventListener("click", function() {
        const title = this.textContent.trim();
        showAdminPage(this.dataset.adminPage, title, this);
    });
});

document.querySelectorAll("[data-refresh]").forEach(button => {
    button.addEventListener("click", function() {
        if (this.dataset.refresh === "users") {
            loadAdminUsers();
            loadAdminStats();
        } else {
            loadAdminActivities();
        }
    });
});

document.getElementById("admin-users-list").addEventListener("click", async function(event) {
    const button = event.target.closest("button[data-user-id]");
    if (!button) {
        return;
    }
    const userId = encodeURIComponent(button.dataset.userId);
    adminNotice.hidden = true;

    if (button.classList.contains("admin-save-role")) {
        const row = button.closest("tr");
        const role = row.querySelector("select").value;
        try {
            const result = await adminApiRequest("/api/admin/users/" + userId, {
                method: "PUT",
                headers: { "Content-Type": "application/json" },
                body: JSON.stringify({ role: role })
            });
            showAdminNotice(result.message || "Role pengguna diperbarui.");
            await Promise.all([loadAdminUsers(), loadAdminStats()]);
        } catch (error) {
            reportAdminError(error);
        }
        return;
    }

    if (!window.confirm("Hapus akun pengguna ini? Aktivitasnya juga akan dihapus.")) {
        return;
    }
    try {
        const result = await adminApiRequest("/api/admin/users/" + userId, {
            method: "DELETE"
        });
        showAdminNotice(result.message || "Pengguna dihapus.");
        await Promise.all([loadAdminUsers(), loadAdminStats()]);
        loadAdminActivities();
    } catch (error) {
        reportAdminError(error);
    }
});

adminMenuToggle.addEventListener("click", function() {
    setAdminMenuOpen(adminMenuToggle.getAttribute("aria-expanded") !== "true");
});

document.addEventListener("click", function(event) {
    if (!adminSidebar.contains(event.target) &&
        !adminMenuToggle.contains(event.target)) {
        setAdminMenuOpen(false);
    }
});

document.addEventListener("keydown", function(event) {
    if (event.key === "Escape" && adminSidebar.classList.contains("menu-open")) {
        setAdminMenuOpen(false);
        adminMenuToggle.focus();
    }
});

window.addEventListener("resize", function() {
    if (window.innerWidth > 800) {
        setAdminMenuOpen(false);
    }
});

adminThemeToggle.addEventListener("click", function() {
    document.body.classList.toggle("dark-mode");
    const isDark = document.body.classList.contains("dark-mode");
    localStorage.setItem("dayflow-theme", isDark ? "dark" : "light");
    updateAdminThemeToggle();
});

document.getElementById("admin-logout").addEventListener("click", async function() {
    try {
        await adminApiRequest("/api/logout", { method: "POST" });
    } catch (error) {
        if (error.status !== 401) {
            console.error(error);
        }
    }
    localStorage.removeItem(adminSessionKey);
    window.location.replace("admin-login.html");
});

if (!adminSession || !adminSession.token || !adminSession.user ||
    adminSession.user.role !== "admin") {
    redirectToAdminLogin();
} else {
    if (localStorage.getItem("dayflow-theme") === "dark") {
        document.body.classList.add("dark-mode");
    }
    document.getElementById("admin-account-name").textContent =
        adminSession.user.nama || "Administrator";
    updateAdminThemeToggle();
    loadAdminStats();
}
