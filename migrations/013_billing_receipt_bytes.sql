DELIMITER $$

CREATE PROCEDURE IF NOT EXISTS billing013_receive(IN t BIGINT UNSIGNED, IN p BIGINT UNSIGNED,
    IN raw_body LONGBLOB)
SQL SECURITY DEFINER
BEGIN
    DECLARE body JSON;
    DECLARE evidence JSON;
    DECLARE digest CHAR(64);
    DECLARE eid VARCHAR(150);
    DECLARE et VARCHAR(80);
    DECLARE prov VARBINARY(50);
    DECLARE acct VARBINARY(120);

    IF raw_body IS NULL OR NOT (CAST(CONVERT(raw_body USING utf8mb4) AS BINARY) <=> raw_body) THEN
        SIGNAL SQLSTATE '45000' SET MESSAGE_TEXT='Provider receipt must be UTF-8';
    END IF;
    SET body=CAST(CONVERT(raw_body USING utf8mb4) AS JSON);
    IF JSON_TYPE(body)<>'OBJECT' OR NOT JSON_CONTAINS_PATH(body,'all','$.eventId','$.eventType','$.provider',
         '$.providerAccountId','$.providerOrderId','$.providerPaymentId','$.currency','$.amount') OR
       JSON_TYPE(JSON_EXTRACT(body,'$.eventId'))<>'STRING' OR
       JSON_TYPE(JSON_EXTRACT(body,'$.eventType'))<>'STRING' OR
       JSON_TYPE(JSON_EXTRACT(body,'$.provider'))<>'STRING' OR
       JSON_TYPE(JSON_EXTRACT(body,'$.providerAccountId'))<>'STRING' OR
       JSON_TYPE(JSON_EXTRACT(body,'$.providerOrderId'))<>'STRING' OR
       JSON_TYPE(JSON_EXTRACT(body,'$.providerPaymentId'))<>'STRING' OR
       JSON_TYPE(JSON_EXTRACT(body,'$.currency'))<>'STRING' OR
       JSON_TYPE(JSON_EXTRACT(body,'$.amount'))<>'STRING' THEN
        SIGNAL SQLSTATE '45000' SET MESSAGE_TEXT='Provider receipt fields are invalid';
    END IF;
    SET eid=JSON_UNQUOTE(JSON_EXTRACT(body,'$.eventId')),
        et=JSON_UNQUOTE(JSON_EXTRACT(body,'$.eventType')),
        prov=JSON_UNQUOTE(JSON_EXTRACT(body,'$.provider')),
        acct=JSON_UNQUOTE(JSON_EXTRACT(body,'$.providerAccountId')),
        digest=SHA2(raw_body,256),
        evidence=JSON_OBJECT('eventId',JSON_EXTRACT(body,'$.eventId'),
            'eventType',JSON_EXTRACT(body,'$.eventType'),'provider',JSON_EXTRACT(body,'$.provider'),
            'providerAccountId',JSON_EXTRACT(body,'$.providerAccountId'),
            'providerOrderId',JSON_EXTRACT(body,'$.providerOrderId'),
            'providerPaymentId',JSON_EXTRACT(body,'$.providerPaymentId'),
            'currency',JSON_EXTRACT(body,'$.currency'),'amount',JSON_EXTRACT(body,'$.amount'));
    CALL billing010_receive(t,p,eid,et,evidence,prov,acct,digest);

    -- Historical receipts have the normalized projection, without the original bytes.
    IF JSON_LENGTH(body)=JSON_LENGTH(evidence) THEN
        UPDATE payment_events SET payload_sha256=digest,billing_revision=billing_revision+1
        WHERE provider=prov AND provider_account_id=acct AND event_key=CAST(eid AS BINARY)
          AND restaurant_id=t AND payment_id=p AND processing_status='LEGACY'
          AND payload_sha256 IS NULL AND payload_json=evidence;
    END IF;
END$$

CREATE PROCEDURE IF NOT EXISTS billing013_event_state(IN eid BIGINT UNSIGNED, IN state_text VARCHAR(32))
SQL SECURITY DEFINER
BEGIN
    CALL billing012_event_state(eid,state_text,'',NULL);
END$$

DELIMITER ;

INSERT IGNORE INTO schema_migrations (version,description)
VALUES ('013','Derive provider receipt classification and digest from the same request bytes');
