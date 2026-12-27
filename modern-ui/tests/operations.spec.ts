import { test, expect, type Page } from "@playwright/test";
type Call = {
  path: string;
  method: string;
  tenant: string | undefined;
  body: unknown;
};
const permissions = [
  "menu.read",
  "menu.manage",
  "tables.read",
  "tables.manage",
  "orders.read",
  "orders.cancel",
  "employees.read",
  "employees.manage",
  "inventory.read",
  "inventory.manage",
  "reports.read",
  "restaurant.settings.manage",
  "billing.read",
  "billing.manage",
  "billing.refund.request",
  "billing.refund.approve",
];
async function setup(page: Page, perms = permissions, denyInventory = false) {
  const calls: Call[] = [];
  const categories = [
    {
      categoryId: 4,
      name: "Starters",
      displayOrder: 0,
      items: [
        {
          itemId: 7,
          categoryId: 4,
          name: "Samosa",
          price: "30.00",
          dietaryLabel: "VEG",
          availabilityStatus: "AVAILABLE",
        },
      ],
    },
  ];
  await page.route("**/api/v1/**", async (route) => {
    const req = route.request(),
      path = new URL(req.url()).pathname.slice("/api/v1".length),
      method = req.method(),
      tenant = req.headers()["x-restaurant-id"];
    const send = (json: object, status = 200) =>
      route.fulfill({ status, json });
    if (path === "/auth/login")
      return send({
        accessToken: "fixture-token",
        user: { name: "QA Owner", userId: 9 },
        memberships: [
          {
            restaurantId: 1,
            restaurantName: "QA Restaurant",
            status: "ACTIVE",
            role: "OWNER",
          },
        ],
      });
    if (
      tenant !== "1" ||
      req.headers().authorization !== "Bearer fixture-token"
    )
      return send({ error: { message: "Unauthorized fixture" } }, 403);
    if (method !== "GET") {
      calls.push({ path, method, tenant, body: req.postDataJSON() });
      if (path === "/menu/categories" && method === "POST") {
        const body = req.postDataJSON();
        if (body.name === "Denied")
          return send(
            {
              error: {
                code: "PLAN_LIMIT_EXCEEDED",
                message: "Plan limit reached",
              },
            },
            403,
          );
        categories.push({
          categoryId: 5,
          name: body.name,
          displayOrder: body.displayOrder,
          items: [],
        });
        return send({ message: "Category created" }, 201);
      }
      if (path === "/tables/3/qr-code/rotate")
        return send({ scanUrl: "http://example.test/customer/?qr=fixture" });
      if (path === "/orders" && method === "POST")
        return send({ order: { orderId: 11, status: "PLACED" } }, 201);
      if (path === "/orders/10/cancel")
        return send({
          order: { orderId: 10, restaurantId: 1, status: "CANCELLED" },
        });
      return send({ error: { message: "Unexpected write" } }, 400);
    }
    if (path === "/inventory" && denyInventory)
      return send(
        {
          error: {
            code: "PLAN_FEATURE_REQUIRED",
            message: "Inventory unavailable",
          },
        },
        403,
      );
    const data: Record<string, object> = {
      "/restaurants/current": {
        restaurant: {
          restaurantId: 1,
          restaurantName: "QA Restaurant",
          currency: "INR",
        },
        tenantContext: {
          restaurantId: 1,
          memberId: 9,
          role: "OWNER",
          permissions: perms,
        },
      },
      "/menu": { categories, addOns: [] },
      "/orders": {
        orders: [
          {
            orderId: 10,
            restaurantId: 1,
            orderNumber: "ORDER-001",
            status: "PLACED",
            paymentStatus: "UNPAID",
          },
        ],
      },
      "/orders/10": { order: { orderId: 10, items: [] } },
      "/employees": { employees: [] },
      "/tables": {
        tables: [
          {
            tableId: 3,
            tableName: "T-03",
            status: "AVAILABLE",
            capacity: 4,
            hasQrCode: true,
          },
        ],
      },
      "/subscriptions/current": {
        subscription: {
          features: { inventory: false, reports: true },
          usage: {},
        },
      },
    };
    return data[path]
      ? send(data[path])
      : send({ error: { message: "Unknown fixture" } }, 404);
  });
  await page.goto("/modern/");
  await page.getByLabel("Email").fill("owner@example.test");
  await page.getByLabel("Password").fill("fixture-password");
  await page.getByRole("button", { name: "Sign in", exact: true }).click();
  await expect(
    page.getByRole("heading", { name: "Overview", exact: true }),
  ).toBeVisible();
  return calls;
}
test("owner creates a category with exact server payload and refreshes; API rejection stays visible", async ({
  page,
}) => {
  const calls = await setup(page);
  await page
    .getByRole("button", { name: "Menu catalog", exact: true })
    .first()
    .click();
  await page.getByRole("button", { name: "Add category", exact: true }).click();
  await page.getByLabel("Category name").fill("Desserts");
  await page.getByLabel("Display order").fill("3");
  await page.getByRole("button", { name: "Confirm", exact: true }).click();
  await expect(page.getByRole("dialog")).toHaveCount(0);
  await expect(
    page.getByText("Category created", { exact: true }),
  ).toBeVisible();
  await expect(
    page.getByLabel("Select category").locator("option"),
  ).toContainText(["Choose…", "Starters", "Desserts"]);
  expect(calls[0]).toEqual({
    path: "/menu/categories",
    method: "POST",
    tenant: "1",
    body: { name: "Desserts", displayOrder: 3 },
  });
  await page.getByRole("button", { name: "Add category", exact: true }).click();
  await page.getByLabel("Category name").fill("Denied");
  await page.getByRole("button", { name: "Confirm", exact: true }).click();
  await expect(page.getByRole("alert")).toContainText("Plan limit reached");
});
test("server permission omission hides menu write controls", async ({
  page,
}) => {
  const calls = await setup(page, ["menu.read"]);
  await page
    .getByRole("button", { name: "Menu catalog", exact: true })
    .first()
    .click();
  await expect(page.getByText("Samosa", { exact: true })).toBeVisible();
  await expect(
    page.getByRole("button", { name: "Add category", exact: true }),
  ).toHaveCount(0);
  expect(calls).toEqual([]);
});
test("table QR rotation requires confirmation and renders server URL", async ({
  page,
}) => {
  const calls = await setup(page);
  await page
    .getByRole("button", { name: "Dining tables", exact: true })
    .first()
    .click();
  await page.getByLabel("Select table").selectOption("3");
  await page.getByRole("button", { name: "Rotate QR", exact: true }).click();
  expect(calls).toEqual([]);
  await page.getByRole("button", { name: "Confirm", exact: true }).click();
  await expect(page.getByLabel("Table scan URL")).toHaveValue(
    "http://example.test/customer/?qr=fixture",
  );
  await expect(
    page.getByRole("img", { name: "Table ordering QR code" }),
  ).toBeVisible();
  expect(calls[0]?.path).toBe("/tables/3/qr-code/rotate");
});
test("cancellation uses dedicated endpoint and reason; unavailable inventory shows lock", async ({
  page,
}) => {
  const calls = await setup(page, permissions, true);
  await page
    .getByRole("button", { name: "Orders", exact: true })
    .first()
    .click();
  await page.getByLabel("Select order").selectOption("10");
  await page.getByRole("button", { name: "Cancel order", exact: true }).click();
  await page.getByLabel("Cancellation reason").fill("QA reason");
  await page.getByRole("button", { name: "Confirm", exact: true }).click();
  await expect(page.getByRole("dialog")).toHaveCount(0);
  expect(calls[0]).toEqual({
    path: "/orders/10/cancel",
    method: "POST",
    tenant: "1",
    body: { reason: "QA reason" },
  });
  await page.getByRole("button", { name: "Inventory", exact: true }).click();
  await expect(page.getByRole("alert")).toContainText(
    "not included in the active subscription",
  );
  await expect(
    page.getByRole("button", { name: "Add ingredient" }),
  ).toHaveCount(0);
});

test("staff order composer sends server-priced line and idempotency key", async ({
  page,
}) => {
  const calls = await setup(page, [...permissions, "orders.create"]);
  await page
    .getByRole("button", { name: "Orders", exact: true })
    .first()
    .click();
  await page.getByLabel("Order menu item").selectOption("7");
  await page.getByLabel("Quantity", { exact: true }).fill("2");
  await page.getByRole("button", { name: "Add order line" }).click();
  await page.getByRole("button", { name: "Review and place order" }).click();
  await page.getByRole("button", { name: "Confirm", exact: true }).click();
  await expect(page.getByRole("dialog")).toHaveCount(0);
  expect(calls[0]?.path).toBe("/orders");
  expect(calls[0]?.body).toEqual({
    idempotencyKey: expect.stringMatching(/^react:[a-f0-9]{32}$/),
    items: [{ itemId: 7, quantity: 2, addonIds: [] }],
  });
});

test("mobile owner management stays within viewport", async ({ page }) => {
  await page.setViewportSize({ width: 390, height: 844 });
  await setup(page);
  await page.getByRole("button", { name: "Open menu" }).click();
  await page
    .getByRole("dialog")
    .getByRole("button", { name: "Menu catalog", exact: true })
    .click();
  await expect(
    page.getByRole("button", { name: "Add category", exact: true }),
  ).toBeVisible();
  expect(
    await page.evaluate(() => document.documentElement.scrollWidth),
  ).toBeLessThanOrEqual(390);
  await page.getByRole("button", { name: "Add category", exact: true }).click();
  await expect(page.getByRole("dialog")).toBeVisible();
  if (process.env.RESTRO_QA_SCREENSHOT)
    await page.screenshot({ path: process.env.RESTRO_QA_SCREENSHOT });
});
