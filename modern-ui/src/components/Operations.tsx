import {
  useEffect,
  useRef,
  useState,
  lazy,
  Suspense,
  type FormEvent,
  type ReactNode,
} from "react";
import { useQuery, useQueryClient } from "@tanstack/react-query";
import {
  Plus,
  Settings,
  AlertCircle,
  LoaderCircle,
  CheckCircle2,
  ExternalLink,
  QrCode,
} from "lucide-react";
import { Button } from "./ui/button";
import { Input } from "./ui/input";
import { Card, CardHeader, CardTitle, CardContent } from "./ui/card";
import {
  Dialog,
  DialogContent,
  DialogTitle,
  DialogDescription,
} from "./ui/dialog";
import { DataTable } from "./DataTable";
import { Status } from "./Status";
import { Metric } from "./Metric";
import {
  ApiError,
  get,
  write,
  type Session,
  type TenantContext,
  type WriteMethod,
} from "../lib/api";
import { money } from "../lib/utils";
const Chart = lazy(() => import("./Chart").then((m) => ({ default: m.Chart })));
// API DTOs vary by module; dynamic fields below are explicitly selected from server responses.
type Row = Record<string, any>;
type Values = Record<string, string>;
type Option = { value: string; label: string };
type Field = {
  key: string;
  label: string;
  value?: string;
  type?: string;
  options?: Option[];
  optional?: boolean;
  min?: string;
  max?: string;
  step?: string;
  maxLength?: number;
};
type Action = {
  title: string;
  path: string;
  method: WriteMethod;
  fields?: Field[];
  detail?: string;
  body?: (v: Values) => unknown;
  qr?: boolean;
};
type Props = {
  route: string;
  session: Session;
  id: string;
  tenant?: TenantContext;
  restaurant?: Row;
  data?: Row;
  dark: boolean;
  onExpired: () => void;
};
const rows = (v: unknown): Row[] =>
  Array.isArray(v) ? v.filter((x) => x && typeof x === "object") : [];
const str = (v: unknown) => (v === null || v === undefined ? "" : String(v));
const opts = (values: string[]): Option[] =>
  values.map((v) => ({ value: v, label: v.replaceAll("_", " ") }));
const choices = (list: Row[], key: string, label: string): Option[] =>
  list
    .filter((x) => x[key] != null)
    .map((x) => ({ value: str(x[key]), label: str(x[label] ?? x[key]) }));
const seg = (v: unknown) => encodeURIComponent(str(v));
const text = (
  key: string,
  label: string,
  value: unknown = "",
  optional = false,
): Field => ({ key, label, value: str(value), optional, maxLength: 255 });
const num = (
  key: string,
  label: string,
  value: unknown = "",
  min = "0",
  step = "1",
  optional = false,
): Field => ({
  key,
  label,
  value: str(value),
  type: "number",
  min,
  step,
  optional,
});
const select = (
  key: string,
  label: string,
  options: Option[],
  value: unknown = "",
): Field => ({ key, label, options, value: str(value) });
const decimal = (key: string, label: string, value: unknown = "") =>
  num(key, label, value, "0", "0.01");
const roles = opts([
  "WAITER",
  "CHEF",
  "CASHIER",
  "MANAGER",
  "INVENTORY_MANAGER",
  "OWNER",
]);
const stages = opts([
  "PLACED",
  "ACCEPTED",
  "PREPARING",
  "READY",
  "SERVED",
  "COMPLETED",
  "DISABLED",
]);
const availability = opts(["AVAILABLE", "UNAVAILABLE", "OUT_OF_STOCK"]);
const dietary = opts(["VEG", "NON_VEG", "VEGAN", "EGG", "OTHER"]);
const asNumber = (v: string) => {
  const n = Number(v);
  if (!Number.isSafeInteger(n) || n < 0)
    throw Error("Enter a valid whole number.");
  return n;
};
function Section({ title, children }: { title: string; children: ReactNode }) {
  return (
    <Card className="min-w-0">
      <CardHeader>
        <CardTitle>{title}</CardTitle>
      </CardHeader>
      <CardContent className="space-y-3">{children}</CardContent>
    </Card>
  );
}
function SimpleTable({
  label,
  data,
  columns,
}: {
  label: string;
  data: Row[];
  columns: [string, string][];
}) {
  return (
    <DataTable
      label={label}
      data={data}
      columns={columns.map(([key, header]) => ({
        accessorKey: key,
        header,
        cell: ({ getValue }: any) =>
          key === "status" ? (
            <Status value={str(getValue())} />
          ) : (
            str(getValue()) || "—"
          ),
      }))}
    />
  );
}
function Selector({
  label,
  list,
  value,
  set,
}: {
  label: string;
  list: Option[];
  value: string;
  set: (s: string) => void;
}) {
  return (
    <label className="flex flex-col gap-1 text-sm font-medium min-w-0">
      {label}
      <select
        className="select"
        value={value}
        onChange={(e) => set(e.target.value)}
      >
        <option value="">Choose…</option>
        {list.map((o) => (
          <option key={o.value} value={o.value}>
            {o.label}
          </option>
        ))}
      </select>
    </label>
  );
}
function safeScanUrl(value: unknown) {
  if (!str(value).trim()) return "";
  try {
    const u = new URL(str(value), location.origin);
    return ["http:", "https:"].includes(u.protocol) &&
      !u.username &&
      !u.password
      ? u.href
      : "";
  } catch {
    return "";
  }
}
function QR({ url }: { url: string }) {
  const [img, setImg] = useState(""),
    [error, setError] = useState(false);
  useEffect(() => {
    let active = true;
    const render = () => {
      if (!active) return;
      try {
        const q = (window as any).qrcode(0, "M");
        q.addData(url);
        q.make();
        setImg(q.createDataURL(5, 4));
      } catch {
        setError(true);
      }
    };
    if ((window as any).qrcode) {
      render();
      return;
    }
    const script = document.createElement("script");
    script.src = import.meta.env.BASE_URL + "vendor/qrcode.js";
    script.onload = render;
    script.onerror = () => {
      if (active) setError(true);
    };
    document.head.append(script);
    return () => {
      active = false;
      script.remove();
    };
  }, [url]);
  return (
    <div className="space-y-2">
      {img && (
        <img
          className="w-48 max-w-full bg-white rounded-lg border"
          src={img}
          alt="Table ordering QR code"
        />
      )}
      {error && (
        <p className="text-sm">QR preview unavailable; use the scan link.</p>
      )}
      <Input readOnly aria-label="Table scan URL" value={url} />
      <div className="flex flex-wrap gap-2">
        <Button asChild variant="outline">
          <a href={url} target="_blank" rel="noreferrer noopener">
            Open scan link <ExternalLink size={14} />
          </a>
        </Button>
        {img && (
          <Button asChild variant="outline">
            <a href={img} download="table-qr.gif">
              Save QR image
            </a>
          </Button>
        )}
      </div>
    </div>
  );
}
export function Operations({
  route,
  session,
  id,
  tenant,
  restaurant,
  data,
  dark,
  onExpired,
}: Props) {
  const qc = useQueryClient(),
    mounted = useRef(true),
    lock = useRef(false);
  const [action, setAction] = useState<Action | null>(null),
    [values, setValues] = useState<Values>({}),
    [busy, setBusy] = useState(false),
    [error, setError] = useState(""),
    [notice, setNotice] = useState(""),
    [scan, setScan] = useState("");
  const [cart, setCart] = useState<
      {
        itemId: number;
        quantity: number;
        name: string;
        variantId?: number;
        addonIds: number[];
      }[]
    >([]),
    [quantity, setQuantity] = useState("1"),
    [cartAddons, setCartAddons] = useState<number[]>([]);
  const cartKey = useRef("");
  const [chosen, setChosen] = useState<Record<string, string>>({}),
    [from, setFrom] = useState(""),
    [to, setTo] = useState(""),
    [granularity, setGranularity] = useState("daily");
  useEffect(() => {
    mounted.current = true;
    return () => {
      mounted.current = false;
    };
  }, []);
  const allowed = (p: string) =>
    String(tenant?.restaurantId) === id &&
    tenant?.permissions?.includes(p) === true;
  const useResource = (path: string, enabled: boolean) =>
    useQuery<Row, Error>({
      queryKey: ["restaurant", id, path],
      queryFn: ({ signal }) => get<Row>(path, session, id, signal),
      enabled,
      retry: false,
      staleTime: 15000,
    });
  const profileSettings = useResource(
    "/restaurants/current/settings",
    route === "settings" && allowed("restaurant.settings.manage"),
  );
  const subscription = useResource(
    "/subscriptions/current",
    ["settings", "plans", "inventory", "reports"].includes(route) &&
      allowed("restaurant.settings.manage"),
  );
  const inventory = useResource(
    "/inventory",
    route === "inventory" && allowed("inventory.read"),
  );
  const invMenu = useResource(
    "/menu",
    route === "inventory" && allowed("menu.read"),
  );
  const params = new URLSearchParams({ granularity, limit: "10" });
  if (from) params.set("from", from);
  if (to) params.set("to", to);
  const reports = useResource(
    "/reports/overview?" + params,
    route === "reports" &&
      allowed("reports.read") &&
      (!from || !to || from <= to),
  );
  const refundPayments = useResource(
    "/payments",
    route === "refunds" && allowed("billing.refund.request"),
  );
  const recipeId = chosen.recipeItem || "";
  const recipe = useResource(
    "/inventory/recipes/" + seg(recipeId),
    route === "inventory" && allowed("inventory.read") && !!recipeId,
  );
  const orderMenu = useResource(
    "/menu",
    route === "orders" && allowed("orders.create") && allowed("menu.read"),
  );
  const orderTables = useResource(
    "/tables",
    route === "orders" && allowed("orders.create") && allowed("tables.read"),
  );
  const orderDetail = useResource(
    "/orders/" + seg(chosen.order || ""),
    route === "orders" && allowed("orders.read") && !!chosen.order,
  );
  const checkoutInvoice = useResource(
    "/billing/orders/" + seg(chosen.checkout || "") + "/invoice",
    route === "pos" &&
      allowed("billing.read") &&
      !!chosen.checkout &&
      chosen.invoice === chosen.checkout,
  );
  const all = [
    profileSettings,
    subscription,
    inventory,
    invMenu,
    reports,
    refundPayments,
    recipe,
    orderMenu,
    orderTables,
    orderDetail,
    checkoutInvoice,
  ];
  const expired = all.some(
    (q) => q.error instanceof ApiError && q.error.status === 401,
  );
  useEffect(() => {
    if (expired) onExpired();
  }, [expired, onExpired]);
  const picked = (key: string, list: Row[], idKey: string) =>
    list.find((r) => str(r[idKey]) === chosen[key]);
  const pick = (
    key: string,
    label: string,
    list: Row[],
    idKey: string,
    labelKey: string,
  ) => (
    <Selector
      label={label}
      list={choices(list, idKey, labelKey)}
      value={chosen[key] || ""}
      set={(v) => {
        if (key === "table") setScan("");
        setChosen((s) => ({ ...s, [key]: v }));
      }}
    />
  );
  const open = (a: Action) => {
    if (lock.current) return;
    setAction(a);
    setError("");
    setNotice("");
    if (route === "tables") setScan("");
    setValues(
      Object.fromEntries((a.fields ?? []).map((f) => [f.key, f.value ?? ""])),
    );
  };
  const btn = (a: Action, disabled = false) => (
    <Button
      size="sm"
      variant="outline"
      disabled={disabled || busy}
      onClick={() => open(a)}
    >
      {a.title}
    </Button>
  );
  const create = (
    title: string,
    path: string,
    fields: Field[],
    body?: (v: Values) => unknown,
    detail?: string,
  ): Action => ({ title, path, method: "POST", fields, body, detail });
  const edit = (
    title: string,
    path: string,
    fields: Field[],
    body?: (v: Values) => unknown,
  ): Action => ({ title, path, method: "PATCH", fields, body });
  const del = (title: string, path: string, detail: string): Action => ({
    title,
    path,
    method: "DELETE",
    detail,
  });
  async function submit(e: FormEvent) {
    e.preventDefault();
    if (!action || lock.current) return;
    lock.current = true;
    setBusy(true);
    setError("");
    try {
      const v = { ...values };
      for (const f of action.fields ?? []) {
        if (f.type !== "password") v[f.key] = (v[f.key] ?? "").trim();
        if (!f.optional && !v[f.key]) throw Error("Enter " + f.label + ".");
      }
      const payload = action.body
        ? action.body(v)
        : action.fields?.length
          ? v
          : undefined;
      const result = await write<Row>(
        action.path,
        action.method,
        session,
        id,
        payload,
      );
      if (!mounted.current) return;
      if (action.path === "/orders" && action.method === "POST") {
        setCart([]);
        cartKey.current = "";
      }
      if (action.qr) {
        const url = safeScanUrl(result.scanUrl);
        setScan(url);
        setNotice(
          url
            ? "QR link returned by server" +
                (result.tableName || result.table?.tableName
                  ? " for " + str(result.tableName ?? result.table?.tableName)
                  : "") +
                "."
            : "Request accepted; no scan link was returned.",
        );
      } else
        setNotice(
          str(result.message) ||
            "Saved successfully. Server data is refreshing.",
        );
      setAction(null);
      await qc.invalidateQueries({ queryKey: ["restaurant", id] });
    } catch (err) {
      if (mounted.current) {
        if (err instanceof ApiError && err.status === 401) {
          onExpired();
          return;
        }
        setError(
          err instanceof Error
            ? err.message
            : "Request failed. Refresh before retrying.",
        );
      }
    } finally {
      lock.current = false;
      if (mounted.current) setBusy(false);
    }
  }
  function state(q: typeof inventory, render: (d: Row) => ReactNode) {
    if (q.isError)
      return (
        <div role="alert" className="rounded-lg border p-4 text-sm space-y-2">
          <p>
            {q.error instanceof ApiError &&
            q.error.code === "PLAN_FEATURE_REQUIRED"
              ? "This feature is not included in the active subscription. "
              : ""}
            {q.error.message}
          </p>
          <Button size="sm" variant="outline" onClick={() => q.refetch()}>
            Retry
          </Button>
        </div>
      );
    if (q.isPending)
      return (
        <p role="status" className="py-4 text-sm text-muted-foreground">
          Loading server data…
        </p>
      );
    return q.data ? render(q.data) : null;
  }
  const denied = () => (
    <p className="text-sm p-4 border rounded-lg">
      Your active workspace does not grant access to this feature.
    </p>
  );
  const menuRows = rows(data?.categories),
    items = menuRows.flatMap((c) =>
      rows(c.items).map((i) => ({
        ...i,
        categoryId: i.categoryId ?? c.categoryId,
      })),
    ),
    addons = rows(data?.addOns);
  const category = picked("category", menuRows, "categoryId"),
    item = picked("item", items, "itemId"),
    addon = picked("addon", addons, "addonId");
  const itemFields = (i?: Row) => [
    select(
      "categoryId",
      "Category",
      choices(menuRows, "categoryId", "name"),
      i?.categoryId,
    ),
    text("name", "Item name", i?.name),
    decimal("price", "Price", i?.price),
    select("dietaryLabel", "Dietary label", dietary, i?.dietaryLabel || "VEG"),
    text("description", "Description", i?.description, true),
    select(
      "availabilityStatus",
      "Availability",
      availability,
      i?.availabilityStatus || "AVAILABLE",
    ),
  ];
  const itemBody = (v: Values) => ({
    ...v,
    categoryId: asNumber(v.categoryId),
  });
  const catFields = (c?: Row) => [
    text("name", "Category name", c?.name),
    num("displayOrder", "Display order", c?.displayOrder ?? 0),
  ];
  const catBody = (v: Values) => ({
    ...v,
    displayOrder: asNumber(v.displayOrder),
  });
  const variantFields = (v?: Row) => [
    text("name", "Variant name", v?.name),
    num(
      "priceDelta",
      "Price difference",
      v?.priceDelta ?? "0.00",
      "-999999",
      "0.01",
    ),
  ];
  const addonFields = (a?: Row) => [
    text("name", "Add-on name", a?.name),
    decimal("price", "Price", a?.price),
  ];
  const tableFields = (t?: Row) => [
    text("tableName", "Table name", t?.tableName),
    num("capacity", "Seats", t?.capacity ?? 4, "1"),
    select(
      "status",
      "Status",
      opts(["AVAILABLE", "OCCUPIED", "RESERVED", "INACTIVE"]),
      t?.status ?? "AVAILABLE",
    ),
  ];
  const tableBody = (v: Values) => ({ ...v, capacity: asNumber(v.capacity) });
  let content: ReactNode = null;
  if (route === "menu" && allowed("menu.manage") && data)
    content = (
      <Section title="Manage menu">
        <div className="flex flex-wrap gap-2">
          {btn(
            create("Add category", "/menu/categories", catFields(), catBody),
          )}
          {btn(
            create("Add menu item", "/menu/items", itemFields(), itemBody),
            !menuRows.length,
          )}
          {btn(create("Add global add-on", "/menu/addons", addonFields()))}
        </div>
        <div className="grid md:grid-cols-3 gap-3">
          <div className="rounded-lg border p-3 space-y-2">
            {pick(
              "category",
              "Select category",
              menuRows,
              "categoryId",
              "name",
            )}
            {category && (
              <div className="flex flex-wrap gap-2">
                {btn(
                  edit(
                    "Edit category",
                    "/menu/categories/" + seg(category.categoryId),
                    catFields(category),
                    catBody,
                  ),
                )}
                {btn(
                  del(
                    "Delete category",
                    "/menu/categories/" + seg(category.categoryId),
                    "Delete " +
                      category.name +
                      "? The server rejects resources in use.",
                  ),
                )}
              </div>
            )}
          </div>
          <div className="rounded-lg border p-3 space-y-2">
            {pick("item", "Select menu item", items, "itemId", "name")}
            {item && (
              <div className="flex flex-wrap gap-2">
                {btn(
                  edit(
                    "Edit item",
                    "/menu/items/" + seg(item.itemId),
                    itemFields(item),
                    itemBody,
                  ),
                )}
                {btn({
                  title: "Change availability",
                  path: "/menu/items/" + seg(item.itemId) + "/availability",
                  method: "PATCH",
                  fields: [
                    select(
                      "availabilityStatus",
                      "Availability",
                      availability,
                      item.availabilityStatus,
                    ),
                  ],
                })}
                {btn(
                  del(
                    "Delete item",
                    "/menu/items/" + seg(item.itemId),
                    "Delete " + item.name + "?",
                  ),
                )}
              </div>
            )}
          </div>
          <div className="rounded-lg border p-3 space-y-2">
            {pick("addon", "Select global add-on", addons, "addonId", "name")}
            {addon && (
              <div className="flex flex-wrap gap-2">
                {btn(
                  edit(
                    "Edit add-on",
                    "/menu/addons/" + seg(addon.addonId),
                    addonFields(addon),
                  ),
                )}
                {btn(
                  del(
                    "Delete add-on",
                    "/menu/addons/" + seg(addon.addonId),
                    "Delete " + addon.name + "?",
                  ),
                )}
              </div>
            )}
          </div>
        </div>
        {item && (
          <div className="grid md:grid-cols-2 gap-3">
            <div className="rounded-lg border p-3 space-y-2">
              <h3 className="font-semibold">Variants · {item.name}</h3>
              {btn(
                create(
                  "Add variant",
                  "/menu/items/" + seg(item.itemId) + "/variants",
                  variantFields(),
                ),
              )}
              {rows(item.variants).map((v) => (
                <div
                  key={v.variantId}
                  className="flex flex-wrap items-center gap-2 border-t pt-2"
                >
                  <span className="mr-auto text-sm">
                    {v.name} · {v.priceDelta}
                  </span>
                  {btn(
                    edit(
                      "Edit variant",
                      "/menu/items/" +
                        seg(item.itemId) +
                        "/variants/" +
                        seg(v.variantId),
                      variantFields(v),
                    ),
                  )}
                  {btn(
                    del(
                      "Delete variant",
                      "/menu/items/" +
                        seg(item.itemId) +
                        "/variants/" +
                        seg(v.variantId),
                      "Remove " + v.name + "?",
                    ),
                  )}
                </div>
              ))}
            </div>
            <div className="rounded-lg border p-3 space-y-2">
              <h3 className="font-semibold">Attached add-ons</h3>
              {addon &&
                btn({
                  title: "Attach selected add-on",
                  path:
                    "/menu/items/" +
                    seg(item.itemId) +
                    "/addons/" +
                    seg(addon.addonId),
                  method: "POST",
                  detail: "Attach " + addon.name + " to " + item.name + "?",
                })}
              {rows(item.addOns).map((a) => (
                <div
                  key={a.addonId}
                  className="flex flex-wrap items-center gap-2 border-t pt-2"
                >
                  <span className="mr-auto text-sm">
                    {a.name} · {a.price}
                  </span>
                  {btn(
                    del(
                      "Detach add-on",
                      "/menu/items/" +
                        seg(item.itemId) +
                        "/addons/" +
                        seg(a.addonId),
                      "Detach " + a.name + " from this item?",
                    ),
                  )}
                </div>
              ))}
            </div>
          </div>
        )}
      </Section>
    );
  if (route === "tables" && allowed("tables.manage") && data) {
    const list = rows(data.tables),
      t = picked("table", list, "tableId");
    content = (
      <Section title="Manage dining tables">
        <div className="flex flex-wrap gap-2">
          {btn({
            ...create("Add table", "/tables", tableFields(), tableBody),
            qr: true,
          })}
        </div>
        {pick("table", "Select table", list, "tableId", "tableName")}
        {t && (
          <div className="flex flex-wrap gap-2">
            {btn(
              edit(
                "Edit table",
                "/tables/" + seg(t.tableId),
                tableFields(t),
                tableBody,
              ),
            )}
            {!t.hasQrCode &&
              t.status !== "INACTIVE" &&
              btn({
                title: "Generate QR",
                path: "/tables/" + seg(t.tableId) + "/qr-code",
                method: "POST",
                qr: true,
              })}
            {t.hasQrCode &&
              t.status !== "INACTIVE" &&
              btn({
                title: "Rotate QR",
                path: "/tables/" + seg(t.tableId) + "/qr-code/rotate",
                method: "POST",
                qr: true,
                detail: "Invalidate the previous QR code and issue a new one?",
              })}
            {t.hasQrCode &&
              btn(
                del(
                  "Revoke QR",
                  "/tables/" + seg(t.tableId) + "/qr-code",
                  "Disable the existing table QR code?",
                ),
              )}
            {btn(
              del(
                "Delete table",
                "/tables/" + seg(t.tableId),
                "Delete " + t.tableName + "?",
              ),
            )}
          </div>
        )}
        {scan && <QR url={scan} />}
      </Section>
    );
  }
  if (route === "team" && allowed("employees.manage") && data) {
    const list = rows(data.employees),
      m = picked("member", list, "memberId");
    content = (
      <Section title="Manage team">
        {btn(
          create(
            "Add employee",
            "/employees",
            [
              text("name", "Full name"),
              { ...text("email", "Email"), type: "email" },
              select("role", "Role", roles, "WAITER"),
              {
                ...text("password", "Initial password", "", true),
                type: "password",
              },
            ],
            (v) => {
              const { password, ...body } = v;
              return password ? { ...body, password } : body;
            },
          ),
        )}
        {pick("member", "Select team member", list, "memberId", "name")}
        {m && String(m.memberId) !== String(tenant?.memberId) && (
          <div className="flex flex-wrap gap-2">
            {btn(
              edit("Change role", "/employees/" + seg(m.memberId) + "/role", [
                select("role", "Role", roles, m.role),
              ]),
            )}
            {btn(
              edit(
                "Change status",
                "/employees/" + seg(m.memberId) + "/status",
                [
                  select(
                    "status",
                    "Status",
                    opts(["ACTIVE", "SUSPENDED"]),
                    m.status,
                  ),
                ],
              ),
            )}
            {btn(
              del(
                "Remove team member",
                "/employees/" + seg(m.memberId),
                "Remove " + m.name + " from this workspace?",
              ),
            )}
          </div>
        )}
      </Section>
    );
  }
  if (
    route === "orders" &&
    data &&
    (allowed("orders.read") ||
      allowed("orders.create") ||
      allowed("orders.cancel") ||
      allowed("orders.serve") ||
      allowed("kitchen.update") ||
      allowed("billing.manage"))
  ) {
    const list = rows(data.orders),
      o = picked("order", list, "orderId");
    const next: Record<string, string> = {
      PLACED: "ACCEPTED",
      ACCEPTED: "PREPARING",
      PREPARING: "READY",
      READY: "SERVED",
      SERVED: "COMPLETED",
    };
    const n = o && next[o.status];
    const canNext =
      n &&
      ((["ACCEPTED", "PREPARING", "READY"].includes(n) &&
        allowed("kitchen.update")) ||
        (n === "SERVED" && allowed("orders.serve")) ||
        (n === "COMPLETED" &&
          (allowed("orders.serve") || allowed("billing.manage"))));
    content = (
      <Section title="Order actions">
        {pick("order", "Select order", list, "orderId", "orderNumber")}
        {o && (
          <>
            <p className="text-sm">
              {o.orderNumber} · {o.status} · {o.paymentStatus}
            </p>
            <div className="flex flex-wrap gap-2">
              {canNext &&
                btn({
                  title: "Mark " + n.toLowerCase(),
                  path: "/orders/" + seg(o.orderId) + "/status",
                  method: "PATCH",
                  detail: "Advance " + o.orderNumber + " to " + n + "?",
                  body: () => ({ status: n }),
                })}
              {allowed("orders.cancel") &&
                ["PLACED", "ACCEPTED"].includes(o.status) &&
                o.paymentStatus === "UNPAID" &&
                String(o.restaurantId) === id &&
                btn(
                  create(
                    "Cancel order",
                    "/orders/" + seg(o.orderId) + "/cancel",
                    [text("reason", "Cancellation reason")],
                    (v) => {
                      if (
                        new TextEncoder().encode(v.reason).length > 255 ||
                        /[\x00-\x1f\x7f]/.test(v.reason)
                      )
                        throw Error("Use one line, up to 255 bytes.");
                      return v;
                    },
                    "Cancel " + o.orderNumber + "? This may restore inventory.",
                  ),
                )}
            </div>
            {allowed("orders.read") &&
              state(orderDetail, (d) => (
                <div className="space-y-2 border-t pt-3">
                  <h3 className="font-semibold">Order details</h3>
                  <SimpleTable
                    label="Order items"
                    data={rows(d.order?.items ?? d.items)}
                    columns={[
                      ["itemName", "Item"],
                      ["quantity", "Quantity"],
                      ["unitPrice", "Unit price"],
                      ["lineTotal", "Line total"],
                    ]}
                  />
                  {rows(d.order?.statusHistory ?? d.statusHistory).length >
                    0 && (
                    <SimpleTable
                      label="Order history"
                      data={rows(d.order?.statusHistory ?? d.statusHistory)}
                      columns={[
                        ["fromStatus", "From"],
                        ["toStatus", "To"],
                        ["createdAt", "Date"],
                        ["reason", "Reason"],
                      ]}
                    />
                  )}
                </div>
              ))}
          </>
        )}
      </Section>
    );
  }
  if (route === "orders" && allowed("orders.create") && allowed("menu.read")) {
    const orderItems = rows(orderMenu.data?.categories)
        .flatMap((c) => rows(c.items))
        .filter((i) => i.availabilityStatus === "AVAILABLE"),
      ci = picked("cartItem", orderItems, "itemId"),
      variants = rows(ci?.variants).filter((v) => v.isActive !== false),
      lineAddons = rows(ci?.addOns).filter((a) => a.isActive !== false),
      qty = Number(quantity),
      tableList = rows(orderTables.data?.tables).filter(
        (t) => t.status !== "INACTIVE",
      );
    const assign = () => {
      if (
        !ci ||
        !Number.isSafeInteger(qty) ||
        qty < 1 ||
        qty > 99 ||
        cart.length >= 50
      )
        return;
      const variant = variants.find(
        (v) => str(v.variantId) === chosen.cartVariant,
      );
      cartKey.current = "";
      setCart((v) => [
        ...v,
        {
          itemId: asNumber(str(ci.itemId)),
          quantity: qty,
          name: ci.name + (variant ? " · " + variant.name : ""),
          ...(variant ? { variantId: asNumber(str(variant.variantId)) } : {}),
          addonIds: cartAddons.filter((a) =>
            lineAddons.some((ad) => Number(ad.addonId) === a),
          ),
        },
      ]);
      setQuantity("1");
      setCartAddons([]);
    };
    const prev = content;
    content = (
      <div className="space-y-4">
        <Section title="Create staff order">
          {state(orderMenu, () => (
            <>
              <div className="grid sm:grid-cols-3 gap-3">
                <Selector
                  label="Order menu item"
                  list={choices(orderItems, "itemId", "name")}
                  value={chosen.cartItem || ""}
                  set={(v) => {
                    setChosen((s) => ({ ...s, cartItem: v, cartVariant: "" }));
                    setCartAddons([]);
                  }}
                />
                <label className="text-sm">
                  Quantity
                  <Input
                    type="number"
                    min={1}
                    max={99}
                    value={quantity}
                    onChange={(e) => setQuantity(e.target.value)}
                  />
                </label>
                <Selector
                  label="Variant (optional)"
                  list={choices(variants, "variantId", "name")}
                  value={chosen.cartVariant || ""}
                  set={(v) => setChosen((s) => ({ ...s, cartVariant: v }))}
                />
              </div>
              {lineAddons.length > 0 && (
                <div className="flex flex-wrap gap-3">
                  {lineAddons.map((a) => (
                    <label
                      key={a.addonId}
                      className="flex items-center gap-2 text-sm"
                    >
                      <input
                        type="checkbox"
                        checked={cartAddons.includes(Number(a.addonId))}
                        onChange={(e) =>
                          setCartAddons((v) =>
                            e.target.checked
                              ? [...v, Number(a.addonId)]
                              : v.filter((x) => x !== Number(a.addonId)),
                          )
                        }
                      />
                      {a.name}
                    </label>
                  ))}
                </div>
              )}
              <Button
                size="sm"
                variant="outline"
                disabled={
                  !ci ||
                  !Number.isSafeInteger(qty) ||
                  qty < 1 ||
                  qty > 99 ||
                  cart.length >= 50 ||
                  busy
                }
                onClick={assign}
              >
                Add order line
              </Button>
            </>
          ))}
          {cart.length > 0 && (
            <div className="space-y-3 rounded-lg border p-3">
              {cart.map((l, i) => (
                <div key={i} className="flex items-center gap-2 border-b pb-2">
                  <span className="text-sm flex-1">
                    {l.quantity} × {l.name}
                    {l.addonIds.length
                      ? " · " + l.addonIds.length + " add-on(s)"
                      : ""}
                  </span>
                  <Button
                    variant="ghost"
                    size="sm"
                    disabled={busy}
                    onClick={() => {
                      cartKey.current = "";
                      setCart((x) => x.filter((_, j) => i !== j));
                    }}
                  >
                    Remove
                  </Button>
                </div>
              ))}
              <Button
                disabled={busy}
                onClick={() => {
                  if (!cartKey.current)
                    cartKey.current =
                      "react:" +
                      Array.from(
                        crypto.getRandomValues(new Uint8Array(16)),
                        (x) => x.toString(16).padStart(2, "0"),
                      ).join("");
                  const key = cartKey.current;
                  open(
                    create(
                      "Place staff order",
                      "/orders",
                      [
                        {
                          ...select(
                            "tableId",
                            "Table (blank = counter)",
                            choices(tableList, "tableId", "tableName"),
                          ),
                          optional: true,
                        },
                        {
                          ...text("notes", "Order notes", "", true),
                          maxLength: 500,
                        },
                      ],
                      (v) => ({
                        idempotencyKey: key,
                        ...(v.tableId ? { tableId: asNumber(v.tableId) } : {}),
                        ...(v.notes ? { notes: v.notes } : {}),
                        items: cart.map(({ name, ...line }) => line),
                      }),
                      "Create " +
                        cart.length +
                        " order line(s). The backend calculates prices and applies inventory rules.",
                    ),
                  );
                }}
              >
                Review and place order
              </Button>
            </div>
          )}
        </Section>
        {prev}
      </div>
    );
  }
  if (
    route === "pos" &&
    data &&
    (allowed("billing.manage") || allowed("billing.read"))
  ) {
    const list = rows(data.orders),
      o = picked("checkout", list, "orderId");
    content = (
      <Section title="Invoice and checkout">
        {pick(
          "checkout",
          "Select billing order",
          list,
          "orderId",
          "orderNumber",
        )}
        {o && (
          <>
            <p className="text-sm">
              {o.orderNumber} · {o.paymentStatus} ·{" "}
              {money(o.totalAmount, o.currency)}
            </p>
            {allowed("billing.read") && (
              <Button
                size="sm"
                variant="outline"
                onClick={() =>
                  setChosen((v) => ({ ...v, invoice: str(o.orderId) }))
                }
              >
                Load server invoice
              </Button>
            )}
            {allowed("billing.manage") &&
              o.paymentStatus === "UNPAID" &&
              o.status !== "CANCELLED" && (
                <div className="flex flex-wrap gap-2">
                  {btn(
                    create(
                      "Issue invoice",
                      "/billing/orders/" + seg(o.orderId) + "/invoice",
                      [
                        {
                          ...decimal("discountAmount", "Discount amount"),
                          optional: true,
                        },
                        {
                          ...num(
                            "discountPercent",
                            "Discount percent",
                            "",
                            "0",
                            "0.01",
                            true,
                          ),
                          max: "100",
                        },
                      ],
                      (v) => {
                        if (v.discountAmount && v.discountPercent)
                          throw Error("Choose one discount method.");
                        return Object.fromEntries(
                          Object.entries(v).filter(([, val]) => val !== ""),
                        );
                      },
                    ),
                  )}
                  {btn(
                    create(
                      "Record payment",
                      "/payments/create",
                      [
                        select(
                          "method",
                          "Payment method",
                          opts(["CASH", "CARD", "UPI", "ONLINE"]),
                          "CASH",
                        ),
                      ],
                      (v) => ({
                        orderId: asNumber(str(o.orderId)),
                        method: v.method,
                      }),
                      "Record the actual payment only. ONLINE may remain pending; this action does not independently verify payment.",
                    ),
                  )}
                </div>
              )}
            {chosen.invoice === str(o.orderId) &&
              allowed("billing.read") &&
              state(checkoutInvoice, (d) =>
                d.invoice ? (
                  <div className="border rounded-lg p-3">
                    <h3 className="font-semibold">
                      {d.invoice.invoiceNumber} · {d.invoice.status}
                    </h3>
                    <SimpleTable
                      label="Invoice lines"
                      data={rows(d.invoice.items)}
                      columns={[
                        ["itemName", "Item"],
                        ["quantity", "Quantity"],
                        ["lineTotal", "Total"],
                      ]}
                    />
                    <p className="text-sm mt-2 font-bold">
                      Total: {money(d.invoice.totalAmount, d.invoice.currency)}
                    </p>
                  </div>
                ) : (
                  <p>No server invoice returned.</p>
                ),
              )}
          </>
        )}
      </Section>
    );
  }
  if (route === "refunds" && data) {
    const list = rows(data.requests ?? data.refundRequests),
      r = picked("refund", list, "requestId"),
      eligible = rows(refundPayments.data?.payments).filter(
        (p) =>
          p.status === "SUCCEEDED" &&
          p.provider === "MANUAL" &&
          p.method !== "ONLINE" &&
          !list.some(
            (q) =>
              q.status === "PENDING" && str(q.paymentId) === str(p.paymentId),
          ),
      );
    if (allowed("billing.refund.request") || allowed("billing.refund.approve"))
      content = (
        <Section title="Refund workflow">
          {allowed("billing.refund.request") &&
            data.canRequest === true &&
            state(refundPayments, (d) => (
              <>
                {pick(
                  "refundPayment",
                  "Select settled offline payment",
                  eligible,
                  "paymentId",
                  "orderNumber",
                )}
                {chosen.refundPayment &&
                  eligible.some(
                    (p) => str(p.paymentId) === chosen.refundPayment,
                  ) &&
                  btn(
                    create(
                      "Request refund",
                      "/payments/" +
                        seg(chosen.refundPayment) +
                        "/refund-requests",
                      [{ ...text("reason", "Refund reason"), maxLength: 240 }],
                      undefined,
                      "Request full offline refund. This does not itself repay the customer.",
                    ),
                  )}
              </>
            ))}
          {pick(
            "refund",
            "Select refund request",
            list,
            "requestId",
            "requestId",
          )}
          {r &&
            allowed("billing.refund.approve") &&
            data.canApprove === true &&
            data.actorId != null &&
            str(r.requestedBy) !== str(data.actorId) &&
            r.status === "PENDING" && (
              <div className="flex flex-wrap gap-2">
                {["APPROVE", "REJECT"].map((decision) => (
                  <span key={decision}>
                    {btn(
                      create(
                        decision === "APPROVE"
                          ? "Approve & record refund"
                          : "Reject request",
                        "/payments/" +
                          seg(r.paymentId) +
                          "/refund-requests/" +
                          seg(r.requestId) +
                          "/decision",
                        [{ ...text("note", "Decision note"), maxLength: 240 }],
                        (v) => ({ decision, note: v.note }),
                        decision === "APPROVE"
                          ? "Confirm the customer has actually been repaid offline. Approval records the full refund and voids the invoice."
                          : "Reject the selected refund request?",
                      ),
                    )}
                  </span>
                ))}
              </div>
            )}
        </Section>
      );
  }
  if (route === "settings")
    content = !allowed("restaurant.settings.manage") ? (
      denied()
    ) : (
      <div className="space-y-4">
        <Section title="Restaurant profile">
          {restaurant && (
            <>
              <p className="text-sm">
                {restaurant.restaurantName} · {restaurant.currency} ·{" "}
                {restaurant.timezone}
              </p>
              {btn(
                edit(
                  "Edit restaurant profile",
                  "/restaurants/current",
                  [
                    text(
                      "restaurantName",
                      "Restaurant name",
                      restaurant.restaurantName,
                    ),
                    {
                      ...text("currency", "Currency", restaurant.currency),
                      maxLength: 3,
                    },
                    decimal(
                      "taxRatePercent",
                      "Tax rate (%)",
                      restaurant.taxRatePercent,
                    ),
                    text("phone", "Phone", restaurant.phone, true),
                    {
                      ...text("email", "Email", restaurant.email, true),
                      type: "email",
                    },
                    text("address", "Address", restaurant.address, true),
                    text("timezone", "Timezone", restaurant.timezone),
                  ],
                  (v) => ({ ...v, currency: v.currency.toUpperCase() }),
                ),
              )}
            </>
          )}
        </Section>
        <Section title="Operational settings">
          {state(profileSettings, (d) => {
            const s = d.settings ?? {},
              inventoryEnabled =
                subscription.data?.subscription?.features?.inventory === true;
            return (
              <>
                <p className="text-sm">
                  QR ordering: {str(s.qr_ordering_enabled ?? "Not set")} ·
                  Deduction: {str(s.inventory_deduction_stage ?? "Not set")}
                </p>
                {btn(
                  edit(
                    "Edit operational settings",
                    "/restaurants/current/settings",
                    [
                      select(
                        "qr_ordering_enabled",
                        "Self-service QR ordering",
                        opts(["true", "false"]),
                        str(s.qr_ordering_enabled ?? "true"),
                      ),
                      text(
                        "receipt_footer",
                        "Receipt footer",
                        s.receipt_footer,
                        true,
                      ),
                      ...(inventoryEnabled
                        ? [
                            select(
                              "inventory_deduction_stage",
                              "Inventory deduction",
                              stages,
                              s.inventory_deduction_stage ?? "ACCEPTED",
                            ),
                          ]
                        : []),
                    ],
                    (v) => ({ settings: v }),
                  ),
                )}
              </>
            );
          })}
        </Section>
      </div>
    );
  if (route === "plans")
    content = !allowed("restaurant.settings.manage")
      ? denied()
      : state(subscription, (d) => {
          const sub = d.subscription ?? {},
            plans = rows(d.availablePlans),
            history = rows(d.history),
            u = sub.usage ?? {};
          return (
            <div className="space-y-4">
              <Section title="Current subscription">
                <div className="flex flex-wrap gap-3 justify-between">
                  <div>
                    <h3 className="text-xl font-bold">
                      {sub.planName ?? sub.planCode ?? "Unavailable"}
                    </h3>
                    <p className="text-sm">
                      {sub.status} · {sub.billingCycle} · {sub.price} ·{" "}
                      {sub.endDate ?? "No expiry"}
                    </p>
                  </div>
                  <div className="flex gap-2 flex-wrap">
                    {sub.billingCycle &&
                      sub.billingCycle !== "FREE" &&
                      btn(
                        create(
                          "Renew subscription",
                          "/subscriptions/renew",
                          [],
                          () => ({}),
                          "Confirm renewal of the current paid subscription.",
                        ),
                      )}
                    {sub.billingCycle &&
                      sub.billingCycle !== "FREE" &&
                      !sub.isExpired &&
                      sub.status !== "CANCELLED" &&
                      btn(
                        create(
                          "Cancel subscription",
                          "/subscriptions/cancel",
                          [],
                          () => ({}),
                          "Cancel paid subscription and revert to Free?",
                        ),
                      )}
                  </div>
                </div>
                <div className="grid sm:grid-cols-3 gap-3">
                  {[
                    ["Menu items", "menuItemsUsed", "maxMenuItems"],
                    ["Employees", "employeesUsed", "maxEmployees"],
                    ["Tables", "tablesUsed", "maxTables"],
                  ].map(([l, a, b]) => (
                    <div key={l} className="border rounded-lg p-3">
                      <p className="text-sm">{l}</p>
                      <strong>
                        {u[a] ?? "—"} / {u[b] ?? "—"}
                      </strong>
                    </div>
                  ))}
                </div>
                <p className="text-sm">
                  Inventory:{" "}
                  {sub.features?.inventory === true
                    ? "Included"
                    : "Not enabled"}{" "}
                  · Reports:{" "}
                  {sub.features?.reports === true ? "Included" : "Not enabled"}
                </p>
              </Section>
              <div className="grid md:grid-cols-2 xl:grid-cols-3 gap-3">
                {plans.map((p) => {
                  const current =
                      p.planCode === sub.effectivePlanCode && !sub.isExpired,
                    lim = p.limits ?? {},
                    over = [
                      ["menuItemsUsed", "maxMenuItems"],
                      ["employeesUsed", "maxEmployees"],
                      ["tablesUsed", "maxTables"],
                    ].some(([a, b]) => Number(u[a]) > Number(lim[b]));
                  return (
                    <Section key={p.planCode} title={p.planName ?? p.planCode}>
                      <strong className="text-xl">
                        {p.price} / {p.billingCycle}
                      </strong>
                      <p className="text-sm">
                        Menu {lim.maxMenuItems ?? "—"} · Staff{" "}
                        {lim.maxEmployees ?? "—"} · Tables{" "}
                        {lim.maxTables ?? "—"}
                      </p>
                      <p className="text-sm">
                        Inventory:{" "}
                        {p.features?.inventory ? "Included" : "Locked"} ·
                        Reports: {p.features?.reports ? "Included" : "Locked"}
                      </p>
                      {over && (
                        <p role="alert" className="text-sm">
                          Current usage exceeds this plan's limits.
                        </p>
                      )}
                      {btn(
                        create(
                          current ? "Current plan" : "Switch to " + p.planCode,
                          "/subscriptions/upgrade",
                          [],
                          () => ({ planCode: p.planCode }),
                          "Confirm change to " +
                            p.planName +
                            " at " +
                            p.price +
                            " / " +
                            p.billingCycle +
                            ".",
                        ),
                        current || over,
                      )}
                    </Section>
                  );
                })}
              </div>
              <Section title="Subscription history">
                <SimpleTable
                  label="Subscription history"
                  data={history}
                  columns={[
                    ["planName", "Plan"],
                    ["status", "Status"],
                    ["price", "Price"],
                    ["startDate", "Start"],
                    ["endDate", "End"],
                  ]}
                />
              </Section>
            </div>
          );
        });
  if (route === "inventory")
    content = !allowed("inventory.read")
      ? denied()
      : state(inventory, (d) => {
          const ingredients = rows(d.ingredients),
            suppliers = rows(d.suppliers),
            orders = rows(d.purchaseOrders),
            tx = rows(d.recentTransactions),
            m = picked("ingredient", ingredients, "ingredientId"),
            s = picked("supplier", suppliers, "supplierId"),
            po = picked("po", orders, "purchaseOrderId"),
            menu = rows(invMenu.data?.categories).flatMap((c) => rows(c.items));
          const can = allowed("inventory.manage");
          const ingredientFields = (a?: Row) => [
            text("name", "Ingredient name", a?.name),
            text("category", "Category", a?.category, true),
            text("unit", "Unit", a?.unit),
            num(
              "lowStockThreshold",
              "Low stock threshold",
              a?.lowStockThreshold ?? "0",
              "0",
              "0.001",
            ),
          ];
          const supplierFields = (a?: Row) => [
            text("name", "Supplier name", a?.name),
            text("phone", "Phone", a?.phone, true),
            { ...text("email", "Email", a?.email, true), type: "email" },
            text("address", "Address", a?.address, true),
          ];
          return (
            <div className="space-y-4">
              <Section title="Stock and deduction">
                <p className="text-sm">
                  Automatic deduction: {d.deductionStage}
                </p>
                {can &&
                  btn(
                    edit("Change deduction stage", "/inventory/settings", [
                      select(
                        "deductionStage",
                        "Deduction stage",
                        stages,
                        d.deductionStage,
                      ),
                    ]),
                  )}
                <SimpleTable
                  label="Ingredients"
                  data={ingredients}
                  columns={[
                    ["name", "Ingredient"],
                    ["unit", "Unit"],
                    ["currentQuantity", "Stock"],
                    ["lowStockThreshold", "Threshold"],
                  ]}
                />
                {can && (
                  <>
                    {btn(
                      create("Add ingredient", "/inventory/ingredients", [
                        ...ingredientFields(),
                        num(
                          "currentQuantity",
                          "Initial quantity",
                          "0",
                          "0",
                          "0.001",
                        ),
                      ]),
                    )}
                    {pick(
                      "ingredient",
                      "Select ingredient",
                      ingredients,
                      "ingredientId",
                      "name",
                    )}
                    {m && (
                      <div className="flex gap-2 flex-wrap">
                        {btn(
                          edit(
                            "Edit ingredient",
                            "/inventory/ingredients/" + seg(m.ingredientId),
                            ingredientFields(m),
                          ),
                        )}
                        {btn(
                          create(
                            "Record stock transaction",
                            "/inventory/transactions",
                            [
                              select(
                                "transactionType",
                                "Type",
                                opts(["PURCHASE", "WASTAGE", "ADJUSTMENT"]),
                                "ADJUSTMENT",
                              ),
                              num(
                                "quantity",
                                "Quantity (signed for adjustment)",
                                "",
                                "-99999999",
                                "0.001",
                              ),
                              text("notes", "Notes", "", true),
                            ],
                            (v) => {
                              if (
                                v.transactionType !== "ADJUSTMENT" &&
                                Number(v.quantity) <= 0
                              )
                                throw Error("Enter a positive quantity.");
                              return {
                                ingredientId: asNumber(str(m.ingredientId)),
                                transactionType: v.transactionType,
                                notes: v.notes || null,
                                ...(v.transactionType === "ADJUSTMENT"
                                  ? { quantityDelta: v.quantity }
                                  : { quantity: v.quantity }),
                              };
                            },
                            "Record a stock movement for " + m.name + ".",
                          ),
                        )}
                      </div>
                    )}
                  </>
                )}
              </Section>
              <Section title="Recipes">
                {pick(
                  "recipeItem",
                  "Select recipe menu item",
                  menu,
                  "itemId",
                  "name",
                )}
                {recipeId &&
                  state(recipe, (r) => (
                    <SimpleTable
                      label="Recipe ingredients"
                      data={rows(r.ingredients)}
                      columns={[
                        ["ingredientName", "Ingredient"],
                        ["unit", "Unit"],
                        ["quantityRequired", "Required"],
                      ]}
                    />
                  ))}
                {can && recipeId && (
                  <>
                    {btn(
                      create(
                        "Save recipe ingredient",
                        "/inventory/recipes",
                        [
                          select(
                            "ingredientId",
                            "Ingredient",
                            choices(ingredients, "ingredientId", "name"),
                          ),
                          num(
                            "quantityRequired",
                            "Quantity required",
                            "",
                            "0.001",
                            "0.001",
                          ),
                        ],
                        (v) => ({
                          menuItemId: asNumber(recipeId),
                          ingredientId: asNumber(v.ingredientId),
                          quantityRequired: v.quantityRequired,
                        }),
                      ),
                      !ingredients.length,
                    )}
                    {rows(recipe.data?.ingredients).map((r) => (
                      <div
                        key={r.ingredientId}
                        className="flex gap-2 items-center"
                      >
                        <span className="text-sm mr-auto">
                          {r.ingredientName}
                        </span>
                        {btn(
                          del(
                            "Remove recipe ingredient",
                            "/inventory/recipes/" +
                              seg(recipeId) +
                              "/" +
                              seg(r.ingredientId),
                            "Remove this recipe line?",
                          ),
                        )}
                      </div>
                    ))}
                  </>
                )}
              </Section>
              <Section title="Suppliers">
                <SimpleTable
                  label="Suppliers"
                  data={suppliers}
                  columns={[
                    ["name", "Supplier"],
                    ["phone", "Phone"],
                    ["email", "Email"],
                    ["address", "Address"],
                  ]}
                />
                {can && (
                  <>
                    {btn(
                      create(
                        "Add supplier",
                        "/inventory/suppliers",
                        supplierFields(),
                      ),
                    )}
                    {pick(
                      "supplier",
                      "Select supplier",
                      suppliers,
                      "supplierId",
                      "name",
                    )}
                    {s &&
                      btn(
                        edit(
                          "Edit supplier",
                          "/inventory/suppliers/" + seg(s.supplierId),
                          supplierFields(s),
                        ),
                      )}
                  </>
                )}
              </Section>
              <Section title="Purchase orders">
                <SimpleTable
                  label="Purchase orders"
                  data={orders}
                  columns={[
                    ["purchaseOrderId", "Order"],
                    ["supplierName", "Supplier"],
                    ["status", "Status"],
                    ["totalAmount", "Total"],
                  ]}
                />
                {can && (
                  <>
                    {btn(
                      create(
                        "Create purchase order",
                        "/inventory/purchase-orders",
                        [
                          select(
                            "supplierId",
                            "Supplier",
                            choices(suppliers, "supplierId", "name"),
                          ),
                          select(
                            "ingredientId",
                            "Ingredient",
                            choices(ingredients, "ingredientId", "name"),
                          ),
                          num("quantity", "Quantity", "", "0.001", "0.001"),
                          decimal("unitCost", "Unit cost"),
                        ],
                        (v) => ({
                          supplierId: asNumber(v.supplierId),
                          status: "ORDERED",
                          items: [
                            {
                              ingredientId: asNumber(v.ingredientId),
                              quantity: v.quantity,
                              unitCost: v.unitCost,
                            },
                          ],
                        }),
                      ),
                      !suppliers.length || !ingredients.length,
                    )}
                    {pick(
                      "po",
                      "Select purchase order",
                      orders,
                      "purchaseOrderId",
                      "purchaseOrderId",
                    )}
                    {po && ["ORDERED", "DRAFT"].includes(po.status) && (
                      <div className="flex flex-wrap gap-2">
                        {po.status === "ORDERED" &&
                          btn(
                            create(
                              "Receive into stock",
                              "/inventory/purchase-orders/" +
                                seg(po.purchaseOrderId) +
                                "/receive",
                              [],
                              undefined,
                              "Record receipt of this purchase order?",
                            ),
                          )}
                        {btn(
                          create(
                            "Cancel purchase order",
                            "/inventory/purchase-orders/" +
                              seg(po.purchaseOrderId) +
                              "/cancel",
                            [],
                            undefined,
                            "Cancel this purchase order?",
                          ),
                        )}
                      </div>
                    )}
                  </>
                )}
              </Section>
              <Section title="Recent stock movements">
                <SimpleTable
                  label="Stock movements"
                  data={tx}
                  columns={[
                    ["ingredientName", "Ingredient"],
                    ["transactionType", "Type"],
                    ["quantityDelta", "Change"],
                    ["createdAt", "Date"],
                  ]}
                />
              </Section>
            </div>
          );
        });
  if (route === "reports")
    content = !allowed("reports.read") ? (
      denied()
    ) : (
      <div className="space-y-4">
        <Section title="Report period">
          <div className="grid sm:grid-cols-3 gap-3">
            <label className="text-sm">
              From
              <Input
                type="date"
                value={from}
                onChange={(e) => setFrom(e.target.value)}
              />
            </label>
            <label className="text-sm">
              To
              <Input
                type="date"
                value={to}
                onChange={(e) => setTo(e.target.value)}
              />
            </label>
            <Selector
              label="Granularity"
              list={opts(["daily", "weekly", "monthly"])}
              value={granularity}
              set={setGranularity}
            />
          </div>
          {from && to && from > to && (
            <p role="alert">From date must not be later than to date.</p>
          )}
        </Section>
        {(!from || !to || from <= to) &&
          state(reports, (d) => {
            const sales = rows(d.sales),
              o = d.orders ?? {},
              p = d.payments ?? {},
              cur = d.currency;
            return (
              <>
                <div className="grid sm:grid-cols-3 gap-3">
                  <Metric
                    label="Non-cancelled revenue"
                    value={money(o.nonCancelledRevenue, cur)}
                    icon={CheckCircle2}
                    note="Selected period"
                  />
                  <Metric
                    label="Net collected"
                    value={money(p.netCollectedAmount, cur)}
                    icon={CheckCircle2}
                    note="Selected period"
                  />
                  <Metric
                    label="Completed orders"
                    value={str(o.completedOrders ?? "—")}
                    icon={CheckCircle2}
                    note="Selected period"
                  />
                </div>
                <Section title="Sales by period">
                  <p className="text-sm">
                    {d.range?.from} – {d.range?.to}
                  </p>
                  {sales.length > 0 && (
                    <Suspense fallback={<p>Loading chart…</p>}>
                      <Chart
                        dark={dark}
                        label="Gross revenue by period"
                        option={{
                          tooltip: { trigger: "axis" },
                          xAxis: {
                            type: "category",
                            data: sales.map((x) => x.period),
                          },
                          yAxis: { type: "value" },
                          series: [
                            {
                              type: "bar",
                              data: sales.map((x) => Number(x.grossRevenue)),
                              itemStyle: { color: "#2f9d70" },
                            },
                          ],
                        }}
                      />
                    </Suspense>
                  )}
                  <SimpleTable
                    label="Sales"
                    data={sales}
                    columns={[
                      ["period", "Period"],
                      ["orderCount", "Orders"],
                      ["paidOrderCount", "Paid"],
                      ["grossRevenue", "Revenue"],
                      ["taxAmount", "Tax"],
                    ]}
                  />
                </Section>
                <Section title="Top menu items">
                  <SimpleTable
                    label="Top items"
                    data={rows(d.topItems)}
                    columns={[
                      ["itemName", "Item"],
                      ["unitsSold", "Units"],
                      ["revenue", "Revenue"],
                    ]}
                  />
                </Section>
                <Section title="Category sales">
                  <SimpleTable
                    label="Categories"
                    data={rows(d.categories)}
                    columns={[
                      ["categoryName", "Category"],
                      ["unitsSold", "Units"],
                      ["revenue", "Revenue"],
                    ]}
                  />
                </Section>
                <Section title="Payment breakdown">
                  <SimpleTable
                    label="Payment breakdown"
                    data={rows(p.breakdown)}
                    columns={[
                      ["method", "Method"],
                      ["status", "Status"],
                      ["transactionCount", "Count"],
                      ["totalAmount", "Amount"],
                    ]}
                  />
                </Section>
                <Section title="Inventory consumption">
                  <SimpleTable
                    label="Inventory usage"
                    data={rows(d.inventory?.items)}
                    columns={[
                      ["ingredientName", "Ingredient"],
                      ["netConsumedQuantity", "Consumed"],
                      ["wastageQuantity", "Wasted"],
                      ["currentQuantity", "Stock"],
                    ]}
                  />
                </Section>
              </>
            );
          })}
      </div>
    );
  if (!content) return null;
  return (
    <div className="space-y-4">
      {notice && (
        <div
          role="status"
          className="flex items-center gap-2 rounded-lg border bg-card p-3 text-sm"
        >
          <CheckCircle2 size={18} className="text-primary" />
          {notice}
        </div>
      )}
      {content}
      <Dialog
        open={action !== null}
        onOpenChange={(v) => {
          if (!v && !busy) setAction(null);
        }}
      >
        <DialogContent
          onEscapeKeyDown={(e) => {
            if (busy) e.preventDefault();
          }}
          onPointerDownOutside={(e) => {
            if (busy) e.preventDefault();
          }}
        >
          <DialogTitle className="text-xl font-bold">
            {action?.title}
          </DialogTitle>
          <DialogDescription className="text-sm mt-2 text-muted-foreground">
            {action?.detail ??
              "Save changes to the current restaurant. The server validates permissions and business rules."}
          </DialogDescription>
          <form className="space-y-4 mt-5" onSubmit={submit}>
            {action?.fields?.map((f) => (
              <label
                key={f.key}
                className="block text-sm font-medium space-y-1"
              >
                <span>{f.label}</span>
                {f.options ? (
                  <select
                    className="select block w-full"
                    required={!f.optional}
                    value={values[f.key] ?? ""}
                    onChange={(e) =>
                      setValues((v) => ({ ...v, [f.key]: e.target.value }))
                    }
                  >
                    <option value="">Choose…</option>
                    {f.options.map((o) => (
                      <option key={o.value} value={o.value}>
                        {o.label}
                      </option>
                    ))}
                  </select>
                ) : (
                  <Input
                    required={!f.optional}
                    type={f.type ?? "text"}
                    min={f.min}
                    max={f.max}
                    step={f.step}
                    maxLength={f.maxLength}
                    autoComplete={
                      f.type === "password" ? "new-password" : "off"
                    }
                    value={values[f.key] ?? ""}
                    onChange={(e) =>
                      setValues((v) => ({ ...v, [f.key]: e.target.value }))
                    }
                  />
                )}
              </label>
            ))}
            {error && (
              <div
                role="alert"
                className="flex gap-2 items-start text-sm border rounded-lg p-3"
              >
                <AlertCircle size={18} className="shrink-0" />
                {error}
              </div>
            )}
            <div className="flex justify-end gap-2">
              <Button
                type="button"
                variant="outline"
                disabled={busy}
                onClick={() => setAction(null)}
              >
                Back
              </Button>
              <Button type="submit" disabled={busy}>
                {busy ? (
                  <LoaderCircle size={16} className="animate-spin" />
                ) : (
                  <Plus size={16} />
                )}{" "}
                {busy ? "Saving…" : "Confirm"}
              </Button>
            </div>
          </form>
        </DialogContent>
      </Dialog>
    </div>
  );
}
