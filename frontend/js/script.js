
// =====================================
// DATA SEMENTARA
// =====================================

let activities = [];
let tasks = [];


// =====================================
// NAVIGASI ANTAR HALAMAN
// =====================================

const navLinks = document.querySelectorAll(".nav-link");
const pages = document.querySelectorAll(".page");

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
    });
});


// =====================================
// FORM TAMBAH AKTIVITAS
// =====================================

const activityForm = document.getElementById("activity-form");

activityForm.addEventListener("submit", function(event) {
    event.preventDefault();

    const activity = {
        id: Date.now(),
        title: document.getElementById("activity-title").value.trim(),
        description: document.getElementById("activity-description").value.trim(),
        date: document.getElementById("activity-date").value,
        start: document.getElementById("activity-start").value,
        end: document.getElementById("activity-end").value,
        status: 0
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

    activities.push(activity);

    activityForm.reset();
    renderActivities();
    updateDashboard();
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

function toggleActivity(id) {
    const activity = activities.find(item => item.id === id);

    if (activity) {
        activity.status = activity.status ? 0 : 1;
    }

    renderActivities();
    updateDashboard();
}

function deleteActivity(id) {
    activities = activities.filter(item => item.id !== id);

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


// =====================================
// LOGOUT SEMENTARA
// =====================================

document.getElementById("logout-btn").addEventListener("click", function(event) {
    event.preventDefault();
    alert("Fitur logout akan dihubungkan dengan sistem login.");
});

console.log("DayFlow berhasil dijalankan!");
