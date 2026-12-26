// Smart Toll Gate Admin Panel — vanilla JS frontend calling FastAPI /api/*

let eventsChart = null;
let revenueChart = null;
let distanceChart = null;
let refreshTimer = null;

function showToast(message, isError = false) {
  const el = document.getElementById("toast");
  el.textContent = message;
  el.className = isError ? "toast error" : "toast";
  clearTimeout(el._timer);
  el._timer = setTimeout(() => el.classList.add("hidden"), 3000);
}

async function api(path, options = {}) {
  const res = await fetch(path, {
    headers: { "Content-Type": "application/json" },
    ...options,
  });
  if (!res.ok) {
    const text = await res.text();
    throw new Error(text || `HTTP ${res.status}`);
  }
  return res.json();
}

function formatTime(iso) {
  if (!iso) return "Never";
  return new Date(iso).toLocaleString();
}

function escapeHtml(str) {
  return String(str ?? "")
    .replace(/&/g, "&amp;")
    .replace(/</g, "&lt;")
    .replace(/>/g, "&gt;")
    .replace(/"/g, "&quot;");
}

// 1. Devices
async function loadDevices() {
  const devices = await api("/api/devices");
  const tbody = document.getElementById("devicesBody");
  if (!devices.length) {
    tbody.innerHTML = '<tr><td colspan="5" class="muted">No gates registered</td></tr>';
    return;
  }

  tbody.innerHTML = devices.map((d) => {
    const nextMode = d.mode === "ENTRY" ? "EXIT" : "ENTRY";
    const badgeClass = d.mode === "ENTRY" ? "badge-entry" : "badge-exit";
    return `
      <tr>
        <td><strong>${escapeHtml(d.gate_id)}</strong></td>
        <td>${escapeHtml(d.name)}</td>
        <td><span class="badge ${badgeClass}">${escapeHtml(d.mode)}</span></td>
        <td>${formatTime(d.last_seen)}</td>
        <td class="actions">
          <button class="btn" onclick="switchMode(${Number(d.gate_id)}, '${nextMode}')">
            Set ${nextMode}
          </button>
          <button class="btn btn-success" onclick="sendCommand(${Number(d.gate_id)}, 'open')">Open</button>
          <button class="btn btn-danger" onclick="sendCommand(${Number(d.gate_id)}, 'close')">Close</button>
        </td>
      </tr>
    `;
  }).join("");
}

async function switchMode(gateId, mode) {
  try {
    await api(`/api/devices/${encodeURIComponent(gateId)}/mode`, {
      method: "PUT",
      body: JSON.stringify({ mode }),
    });
    showToast(`${gateId} switched to ${mode}`);
    await loadDevices();
  } catch (err) {
    showToast(`Mode update failed: ${err.message}`, true);
  }
}

async function sendCommand(gateId, action) {
  try {
    await api(`/api/devices/${encodeURIComponent(gateId)}/command`, {
      method: "POST",
      body: JSON.stringify({ action }),
    });
    showToast(`Sent "${action}" to ${gateId}`);
  } catch (err) {
    showToast(`Command failed: ${err.message}`, true);
  }
}

// 2. Routes
async function loadRoutes() {
  const routes = await api("/api/routes");
  const tbody = document.getElementById("routesBody");
  if (!routes.length) {
    tbody.innerHTML = '<tr><td colspan="4" class="muted">No routes configured</td></tr>';
    return;
  }

  tbody.innerHTML = routes.map((r, idx) => `
    <tr>
      <td>${escapeHtml(r.entry_gate_id)}</td>
      <td>${escapeHtml(r.exit_gate_id)}</td>
      <td>
        <input type="number" class="price-input" id="price_${idx}"
               step="0.01" min="0" value="${Number(r.price).toFixed(2)}">
      </td>
      <td>
        <button class="btn" onclick="updateRoutePrice(${Number(r.entry_gate_id)}, ${Number(r.exit_gate_id)}, 'price_${idx}')">
          Save
        </button>
      </td>
    </tr>
  `).join("");
}

async function updateRoutePrice(entryGate, exitGate, inputId) {
  const price = Number(document.getElementById(inputId).value);
  try {
    await api("/api/routes", {
      method: "PUT",
      body: JSON.stringify({ entry_gate_id: entryGate, exit_gate_id: exitGate, price }),
    });
    showToast(`Updated ${entryGate} -> ${exitGate} to ${price.toFixed(2)}`);
    await loadRoutes();
  } catch (err) {
    showToast(`Route save failed: ${err.message}`, true);
  }
}

// 3. Users
async function loadUsers() {
  const users = await api("/api/users");
  const tbody = document.getElementById("usersBody");
  if (!users.length) {
    tbody.innerHTML = '<tr><td colspan="4" class="muted">No RFID users registered</td></tr>';
    return;
  }

  tbody.innerHTML = users.map((u) => `
    <tr>
      <td><code>${escapeHtml(u.rfid_uid)}</code></td>
      <td>${escapeHtml(u.owner_name)}</td>
      <td><strong>${Number(u.balance).toFixed(2)}</strong></td>
      <td class="actions">
        <button class="btn btn-success" onclick="topupUser('${escapeHtml(u.rfid_uid)}', 10)">+10</button>
        <button class="btn btn-secondary" onclick="topupUser('${escapeHtml(u.rfid_uid)}', 50)">+50</button>
      </td>
    </tr>
  `).join("");
}

async function topupUser(uid, amount) {
  try {
    await api(`/api/users/${encodeURIComponent(uid)}/topup`, {
      method: "POST",
      body: JSON.stringify({ amount }),
    });
    showToast(`Added ${amount} to ${uid}`);
    await loadUsers();
  } catch (err) {
    showToast(`Top-up failed: ${err.message}`, true);
  }
}

// 4. Telemetry Table, Distance Chart & Cumulative Revenue Chart
async function loadTelemetry() {
  const rows = await api("/api/telemetry?limit=200");
  renderDistanceChart(rows.slice(0, 40));
  renderRevenueChart(rows);

  const tbody = document.getElementById("telemetryBody");
  const latest = rows.slice(0, 25);
  if (!latest.length) {
    tbody.innerHTML = '<tr><td colspan="7" class="muted">No telemetry events yet</td></tr>';
    return;
  }

  tbody.innerHTML = latest.map((r) => {
    let badge = "badge-status";
    if (r.event_type === "ENTRY") badge = "badge-entry";
    else if (r.event_type === "EXIT_OK") badge = "badge-ok";
    else if (r.event_type === "EXIT_DENIED" || r.event_type === "UNKNOWN_CARD") badge = "badge-denied";

    return `
      <tr>
        <td>${formatTime(r.time)}</td>
        <td>${escapeHtml(r.gate_id)}</td>
        <td><span class="badge ${badge}">${escapeHtml(r.event_type)}</span></td>
        <td>${r.rfid_uid ? `<code>${escapeHtml(r.rfid_uid)}</code>` : "-"}</td>
        <td>${r.distance_cm != null ? Number(r.distance_cm).toFixed(1) : "-"}</td>
        <td>${r.amount != null ? Number(r.amount).toFixed(2) : "-"}</td>
        <td>${escapeHtml(r.gate_state || "-")}</td>
      </tr>
    `;
  }).join("");
}

function renderDistanceChart(rows) {
  if (typeof Chart === "undefined") return;

  // Keep valid ultrasonic readings (>= 0 cm) in chronological order (oldest -> newest)
  const valid = rows
    .filter((r) => r.distance_cm != null && Number(r.distance_cm) >= 0)
    .reverse();

  const labels = valid.map((r) =>
    new Date(r.time).toLocaleTimeString([], { hour: "2-digit", minute: "2-digit", second: "2-digit" })
  );

  // Build one series per gate so each gate's readings are easy to distinguish
  const gateIds = Array.from(new Set(valid.map((r) => r.gate_id))).sort((a, b) => a - b);
  const colors = ["#2563eb", "#7c3aed", "#0891b2", "#d97706"];

  const datasets = gateIds.map((gateId, idx) => {
    const color = colors[idx % colors.length];
    return {
      label: `Gate ${gateId} (cm)`,
      data: valid.map((r) => (r.gate_id === gateId ? Number(r.distance_cm) : null)),
      borderColor: color,
      backgroundColor: color,
      spanGaps: true,
      tension: 0.25,
      pointRadius: 3,
    };
  });

  // Add a dashed reference line at the 40 cm vehicle detection threshold
  if (labels.length) {
    datasets.push({
      label: "Detection Threshold (40 cm)",
      data: labels.map(() => 40),
      borderColor: "#dc2626",
      borderDash: [6, 6],
      borderWidth: 2,
      pointRadius: 0,
      fill: false,
    });
  }

  const ctx = document.getElementById("distanceChart");
  if (distanceChart) distanceChart.destroy();
  distanceChart = new Chart(ctx, {
    type: "line",
    data: { labels, datasets },
    options: {
      responsive: true,
      maintainAspectRatio: false,
      animation: false,
      scales: {
        y: { beginAtZero: true, title: { display: true, text: "Distance (cm)" } },
      },
    },
  });
}

function renderRevenueChart(rows) {
  if (typeof Chart === "undefined") return;

  // Paid exits in chronological order (oldest -> newest)
  const paidExits = rows
    .filter((r) => r.event_type === "EXIT_OK" && r.amount != null)
    .reverse();

  let running = 0;
  const labels = [];
  const cumulative = [];
  const amounts = [];

  for (const r of paidExits) {
    const amt = Number(r.amount);
    running += amt;
    labels.push(new Date(r.time).toLocaleTimeString([], { hour: "2-digit", minute: "2-digit", second: "2-digit" }));
    cumulative.push(Number(running.toFixed(2)));
    amounts.push(amt);
  }

  const count = paidExits.length;
  const avg = count ? running / count : 0;
  const last = count ? amounts[count - 1] : null;

  document.getElementById("currentRevenue").textContent = running.toFixed(2);
  document.getElementById("paidExitsCount").textContent = String(count);
  document.getElementById("avgToll").textContent = avg.toFixed(2);
  document.getElementById("lastToll").textContent = last != null ? `+${last.toFixed(2)}` : "-";

  const ctx = document.getElementById("revenueChart");
  if (revenueChart) revenueChart.destroy();
  revenueChart = new Chart(ctx, {
    type: "line",
    data: {
      labels,
      datasets: [
        {
          label: "Cumulative Revenue",
          data: cumulative,
          borderColor: "#16a34a",
          backgroundColor: "rgba(22, 163, 74, 0.14)",
          fill: true,
          tension: 0.25,
          pointRadius: 3.5,
          pointBackgroundColor: "#15803d",
        },
      ],
    },
    options: {
      responsive: true,
      maintainAspectRatio: false,
      animation: false,
      plugins: {
        legend: { display: false },
        tooltip: {
          callbacks: {
            label: (c) => {
              const stepAmt = amounts[c.dataIndex];
              return `+${stepAmt.toFixed(2)}  (Total: ${Number(c.parsed.y).toFixed(2)})`;
            },
          },
        },
      },
      scales: {
        y: { beginAtZero: true, title: { display: true, text: "Total Revenue" } },
      },
    },
  });
}

async function loadCharts() {
  if (typeof Chart === "undefined") return;
  const stats = await api("/api/telemetry/stats?hours=24");

  // Group hourly buckets across gates
  const byBucket = new Map();
  for (const row of stats) {
    const label = new Date(row.bucket).toLocaleTimeString([], { hour: "2-digit", minute: "2-digit" });
    const acc = byBucket.get(label) || { entries: 0, exits_ok: 0, exits_denied: 0, revenue: 0 };
    acc.entries += Number(row.entries);
    acc.exits_ok += Number(row.exits_ok);
    acc.exits_denied += Number(row.exits_denied);
    acc.revenue += Number(row.revenue);
    byBucket.set(label, acc);
  }

  const labels = Array.from(byBucket.keys());
  const entries = labels.map((k) => byBucket.get(k).entries);
  const exitsOk = labels.map((k) => byBucket.get(k).exits_ok);
  const exitsDenied = labels.map((k) => byBucket.get(k).exits_denied);

  const eventsCtx = document.getElementById("eventsChart");
  if (eventsChart) eventsChart.destroy();
  eventsChart = new Chart(eventsCtx, {
    type: "bar",
    data: {
      labels,
      datasets: [
        { label: "Entries", data: entries, backgroundColor: "#3b82f6" },
        { label: "Exits OK", data: exitsOk, backgroundColor: "#16a34a" },
        { label: "Denied", data: exitsDenied, backgroundColor: "#dc2626" },
      ],
    },
    options: {
      responsive: true,
      maintainAspectRatio: false,
      animation: false,
      scales: { y: { beginAtZero: true } },
    },
  });
}

async function refreshAll() {
  try {
    await Promise.all([
      loadDevices(),
      loadRoutes(),
      loadUsers(),
      loadTelemetry(),
      loadCharts(),
    ]);
  } catch (err) {
    showToast(`Failed to load data: ${err.message}`, true);
  }
}

function setupAutoRefresh() {
  clearInterval(refreshTimer);
  const checkbox = document.getElementById("autoRefresh");
  if (checkbox.checked) {
    refreshTimer = setInterval(refreshAll, 5000);
  }
}

document.addEventListener("DOMContentLoaded", () => {
  document.getElementById("refreshBtn").addEventListener("click", refreshAll);
  document.getElementById("autoRefresh").addEventListener("change", setupAutoRefresh);

  document.getElementById("routeForm").addEventListener("submit", async (e) => {
    e.preventDefault();
    const entry_gate_id = Number(document.getElementById("routeEntry").value);
    const exit_gate_id = Number(document.getElementById("routeExit").value);
    const price = Number(document.getElementById("routePrice").value);
    try {
      await api("/api/routes", {
        method: "PUT",
        body: JSON.stringify({ entry_gate_id, exit_gate_id, price }),
      });
      e.target.reset();
      showToast(`Saved route ${entry_gate_id} -> ${exit_gate_id}`);
      await loadRoutes();
    } catch (err) {
      showToast(`Route save failed: ${err.message}`, true);
    }
  });

  document.getElementById("userForm").addEventListener("submit", async (e) => {
    e.preventDefault();
    const rfid_uid = document.getElementById("userUid").value.trim().toUpperCase();
    const owner_name = document.getElementById("userName").value.trim();
    const balance = Number(document.getElementById("userBalance").value);
    try {
      await api("/api/users", {
        method: "POST",
        body: JSON.stringify({ rfid_uid, owner_name, balance }),
      });
      e.target.reset();
      showToast(`Saved card ${rfid_uid}`);
      await loadUsers();
    } catch (err) {
      showToast(`Save card failed: ${err.message}`, true);
    }
  });

  refreshAll();
  setupAutoRefresh();
});
