#!/usr/bin/env bash
set -euo pipefail

# Run as the database administrator. The migration login never provisions application users.
mode=${1:?Specify migration, runtime, upgrade-runtime or bootstrap-admin}
schema=${DB_NAME:-restaurant_saas}
migrator=${DB_MIGRATION_USER:?DB_MIGRATION_USER is required}
host=${DB_HOST:-127.0.0.1}
port=${DB_PORT:-3306}
admin=${DB_ADMIN_USER:?DB_ADMIN_USER is required}
admin_password=${DB_ADMIN_PASSWORD:?DB_ADMIN_PASSWORD is required}
policy=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)/docker/billing-grants.conf

valid_name() { [[ $1 =~ ^[a-z0-9_]+$ && ${#1} -le $2 ]]; }
valid_name "$schema" 64 && valid_name "$migrator" 32 || { echo 'Invalid schema or migration login name' >&2; exit 1; }
mysql_admin() {
    if ! MYSQL_PWD="$admin_password" mysql --protocol=TCP --host="$host" --port="$port" --user="$admin" >/dev/null 2>&1; then
        echo 'Database account provisioning failed. Check administrator access, schema and account state.' >&2
        exit 1
    fi
}
create_login() {
    local name=$1 password=$2 quoted
    [[ $password =~ ^[[:graph:]]{24,}$ ]] || { echo 'Use a generated database password of at least 24 visible characters' >&2; exit 1; }
    quoted=${password//\'/\'\'}
    printf "SET SESSION sql_mode='NO_BACKSLASH_ESCAPES';\nCREATE USER '%s'@'%%' IDENTIFIED BY '%s';\n" "$name" "$quoted"
}

case "$mode" in
    migration)
        password=${DB_MIGRATION_PASSWORD:?DB_MIGRATION_PASSWORD is required}
        create_login "$migrator" "$password" | mysql_admin
        printf "GRANT SELECT, INSERT, UPDATE, CREATE, DROP, ALTER, INDEX, REFERENCES, TRIGGER, CREATE VIEW, SHOW VIEW, CREATE ROUTINE, EXECUTE ON \x60%s\x60.* TO '%s'@'%%';\n" "$schema" "$migrator" | mysql_admin
        ;;
    runtime|upgrade-runtime)
        runtime=${DB_RUNTIME_USER:?DB_RUNTIME_USER is required}
        worker=${DB_BILLING_USER:?DB_BILLING_USER is required}
        runtime_password=${DB_RUNTIME_PASSWORD:?DB_RUNTIME_PASSWORD is required}
        worker_password=${DB_BILLING_PASSWORD:?DB_BILLING_PASSWORD is required}
        valid_name "$runtime" 32 && valid_name "$worker" 32 && [[ $runtime != "$worker" && $runtime != "$migrator" && $worker != "$migrator" && $runtime_password != "$worker_password" && $runtime_password != "${DB_MIGRATION_PASSWORD:-}" && $worker_password != "${DB_MIGRATION_PASSWORD:-}" ]] || {
            echo 'Runtime, billing and migration users must be separate' >&2; exit 1;
        }
        {
            if [[ $mode == runtime ]]; then
                create_login "$runtime" "$runtime_password"
                create_login "$worker" "$worker_password"
            else
                # Quiesce both application accounts before replacing their effective table/routine grants.
                printf "REVOKE ALL PRIVILEGES, GRANT OPTION FROM '%s'@'%%', '%s'@'%%';\n" "$runtime" "$worker"
            fi
            while IFS='|' read -r principal privileges resource; do
                case "$principal" in runtime) user=$runtime ;; billing) user=$worker ;; *) continue ;; esac
                case "$resource" in
                    '*') printf "GRANT %s ON \x60%s\x60.* TO '%s'@'%%';\n" "$privileges" "$schema" "$user" ;;
                    'PROCEDURE '*) printf "GRANT %s ON PROCEDURE \x60%s\x60.\x60%s\x60 TO '%s'@'%%';\n" "$privileges" "$schema" "${resource#PROCEDURE }" "$user" ;;
                    *) printf "GRANT %s ON \x60%s\x60.\x60%s\x60 TO '%s'@'%%';\n" "$privileges" "$schema" "$resource" "$user" ;;
                esac
            done < "$policy"
        } | mysql_admin
        ;;
    bootstrap-admin)
        bootstrap=${DB_BOOTSTRAP_USER:?DB_BOOTSTRAP_USER is required}
        runtime=${DB_RUNTIME_USER:?DB_RUNTIME_USER is required}
        worker=${DB_BILLING_USER:?DB_BILLING_USER is required}
        valid_name "$bootstrap" 32 && [[ $bootstrap != "$runtime" && $bootstrap != "$worker" && $bootstrap != "$migrator" && $bootstrap != "$admin" ]] || {
            echo 'Use a separate, valid bootstrap database login' >&2; exit 1;
        }
        [[ -t 0 ]] || { echo 'An interactive terminal is required' >&2; exit 1; }
        read -r -s -p 'New provisioning database password: ' bootstrap_password
        printf '\n' >&2
        read -r -s -p 'Confirm provisioning database password: ' confirmation
        printf '\n' >&2
        [[ $bootstrap_password == "$confirmation" && $bootstrap_password =~ ^[[:graph:]]{24,}$ ]] || {
            echo 'Passwords must match and contain at least 24 visible characters' >&2; exit 1;
        }
        {
            create_login "$bootstrap" "$bootstrap_password"
            printf "GRANT EXECUTE ON PROCEDURE \x60%s\x60.\x60bootstrap_first_super_admin\x60 TO '%s'@'%%';\n" "$schema" "$bootstrap"
        } | mysql_admin
        ;;
    *) echo 'Specify migration, runtime, upgrade-runtime or bootstrap-admin' >&2; exit 1 ;;
esac
