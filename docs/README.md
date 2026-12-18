# Multi-Restaurant SaaS Management & Kitchen Automation Platform

## Project identity

A multi-tenant SaaS platform where independent restaurant owners
register, automatically receive a restaurant workspace and start with
the Free plan. Restaurants manage menus, tables, QR ordering, employees,
kitchen tickets, billing, inventory and reports.

## Core goals

-   One platform serves many independent restaurants.
-   Each restaurant's data is isolated from every other restaurant.
-   New owner registration provisions a user, restaurant, owner
    membership and Free subscription atomically.
-   Orders move from customer/waiter to kitchen and then billing.
-   Demonstrate DBMS, OOPS, Computer Networks and Operating Systems
    concepts in a practical C++ project.

## Roles

-   Platform Super Admin: manages tenants, plans and platform health.
-   Restaurant Owner: full control of their restaurant.
-   Manager: authorized daily operations.
-   Waiter: tables and orders.
-   Chef: kitchen tickets and preparation status.
-   Cashier: invoices and payment records.
-   Inventory Manager: ingredients and stock.
-   Customer: public menu and ordering.

## Technology

-   C++20 + Drogon backend
-   MySQL 8 / InnoDB
-   REST APIs over HTTPS
-   Authenticated WebSockets for kitchen updates
-   HTML/CSS/JavaScript frontend; React is optional
-   JWT access tokens, rotating refresh tokens, Argon2id password
    hashing
-   CMake, GoogleTest, Git, Docker

## MVP sequence

1.  Foundation and database.
2.  Owner registration, email verification and login.
3.  Automatic restaurant and Free-plan provisioning.
4.  Tenant isolation and role-based access.
5.  Restaurant settings and employee management.
6.  Menu, tables and QR codes.
7.  Customer ordering and Kitchen Display System.
8.  POS, billing and payment records.
9.  Inventory and reports.
10. Security testing and deployment.

## Engineering rules

Controllers stay thin; business logic belongs in services. Use prepared
statements, transactions, tenant-scoped queries and backend
authorization. Never trust client-side payment success or a
browser-supplied restaurant ID as proof of access. Do not leave fake
data in production.

## Documentation

Read `PROJECT_REQUIREMENTS.md`, `TECH_STACK.md`, `ARCHITECTURE.md`,
`DATABASE_SCHEMA.md`, `API_SPEC.md`, `SECURITY.md` and
`IMPLEMENTATION_ROADMAP.md` before implementation.
